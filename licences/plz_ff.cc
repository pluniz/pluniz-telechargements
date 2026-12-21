// Pluniz — décodage vidéo logiciel et ouverture de fichiers avec FFmpeg (bibliothèques partagées LGPL 2.1, non modifiées).
#include <android/log.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <mutex>
#include <string>
#include <string.h>
#include <unistd.h>
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
#include <libswscale/swscale.h>
}
#define LOGE(...) ((void)__android_log_print(ANDROID_LOG_ERROR, "plz_ff", __VA_ARGS__))
#define VF(R, N, ...) extern "C" JNIEXPORT R JNICALL Java_androidx_media3_decoder_ffmpeg_FfmpegVideoDecoder_##N(JNIEnv *env, jobject thiz, ##__VA_ARGS__)
#define DF(R, N, ...) extern "C" JNIEXPORT R JNICALL Java_app_pluniz_player_FfDemux_##N(JNIEnv *env, jobject thiz, ##__VA_ARGS__)

/* ---------------- décodage vidéo ---------------- */
static const int SLOTS = 32;
struct Vid { AVCodecContext *c = nullptr; AVPacket *p = nullptr; AVFrame *f = nullptr; AVFrame *slot[SLOTS] = {}; SwsContext *sws = nullptr; SwsContext *rgb = nullptr;
  ANativeWindow *win = nullptr; jobject surf = nullptr; int ww = 0, wh = 0, wf = 0; std::mutex m; bool rgba = false; };
static void dropWin(JNIEnv *env, Vid *v) { if (v->win) ANativeWindow_release(v->win); v->win = nullptr; if (v->surf) env->DeleteGlobalRef(v->surf); v->surf = nullptr; v->ww = v->wh = v->wf = 0; }
static void freeVid(JNIEnv *env, Vid *v) { if (!v) return; { std::lock_guard<std::mutex> l(v->m); dropWin(env, v); for (auto &s : v->slot) av_frame_free(&s); }
  sws_freeContext(v->sws); sws_freeContext(v->rgb); av_packet_free(&v->p); av_frame_free(&v->f); avcodec_free_context(&v->c); delete v; }

VF(jlong, nInit, jstring name, jbyteArray extra, jint w, jint h, jint tag, jint threads) {
  const char *n = env->GetStringUTFChars(name, nullptr); const AVCodec *codec = avcodec_find_decoder_by_name(n); env->ReleaseStringUTFChars(name, n);
  if (!codec) return 0;
  Vid *v = new Vid(); v->c = avcodec_alloc_context3(codec); v->p = av_packet_alloc(); v->f = av_frame_alloc();
  if (!v->c || !v->p || !v->f) { freeVid(env, v); return 0; }
  if (w > 0 && h > 0) { v->c->width = v->c->coded_width = w; v->c->height = v->c->coded_height = h; }
  v->c->codec_tag = (unsigned)tag; v->c->pkt_timebase = AVRational{1, 1000000};
  v->c->thread_count = threads; v->c->err_recognition = AV_EF_IGNORE_ERR; v->c->workaround_bugs = FF_BUG_AUTODETECT;
  if (extra) { jsize s = env->GetArrayLength(extra); if (s > 0) { v->c->extradata = (uint8_t *)av_mallocz(s + AV_INPUT_BUFFER_PADDING_SIZE); if (v->c->extradata) { v->c->extradata_size = s; env->GetByteArrayRegion(extra, 0, s, (jbyte *)v->c->extradata); } } }
  int r = avcodec_open2(v->c, codec, nullptr); if (r < 0) { LOGE("open2 %d", r); freeVid(env, v); return 0; }
  return (jlong)v; }

/* retour : emplacement de l'image (>= 0), -1 = pas encore d'image, -2 = erreur. info = {pts, largeur affichée, hauteur} */
VF(jint, nDecode, jlong h, jobject data, jint size, jlong pts, jboolean key, jlongArray info) {
  Vid *v = (Vid *)h; if (!v) return -2; uint8_t *d = (uint8_t *)env->GetDirectBufferAddress(data); if (!d) return -2;
  if (size > 0) { if (av_new_packet(v->p, size) < 0) return -2; memcpy(v->p->data, d, size); v->p->pts = pts; v->p->dts = AV_NOPTS_VALUE; if (key) v->p->flags |= AV_PKT_FLAG_KEY;
    int r = avcodec_send_packet(v->c, v->p); av_packet_unref(v->p); if (r < 0 && r != AVERROR(EAGAIN) && r != AVERROR_INVALIDDATA) { LOGE("send %d", r); if (r == AVERROR(ENOMEM)) return -2; } }
  int r = avcodec_receive_frame(v->c, v->f); if (r < 0) return -1;
  AVFrame *f = v->f; int s = -1; { std::lock_guard<std::mutex> l(v->m); for (int i = 0; i < SLOTS; i++) if (!v->slot[i]) { v->slot[i] = av_frame_alloc(); s = i; break; } }
  if (s < 0 || !v->slot[s]) { av_frame_unref(f); return -1; }
  AVFrame *o = v->slot[s]; int64_t t = f->best_effort_timestamp != AV_NOPTS_VALUE ? f->best_effort_timestamp : (f->pts != AV_NOPTS_VALUE ? f->pts : pts);
  AVRational sar = f->sample_aspect_ratio.num > 0 ? f->sample_aspect_ratio : AVRational{1, 1};
  if (f->format == AV_PIX_FMT_YUV420P || f->format == AV_PIX_FMT_YUVJ420P) av_frame_move_ref(o, f);
  else { o->format = AV_PIX_FMT_YUV420P; o->width = f->width; o->height = f->height;
    v->sws = sws_getCachedContext(v->sws, f->width, f->height, (AVPixelFormat)f->format, f->width, f->height, AV_PIX_FMT_YUV420P, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
    if (!v->sws || av_frame_get_buffer(o, 0) < 0) { av_frame_unref(f); std::lock_guard<std::mutex> l(v->m); av_frame_free(&v->slot[s]); return -1; }
    sws_scale(v->sws, f->data, f->linesize, 0, f->height, o->data, o->linesize); av_frame_unref(f); }
  int64_t dw = av_rescale(o->width, sar.num, sar.den); if (dw < o->width / 4 || dw > (int64_t)o->width * 4) dw = o->width;
  jlong out[3] = {(jlong)t, (jlong)dw, (jlong)o->height}; env->SetLongArrayRegion(info, 0, 3, out); return s; }

VF(void, nFree, jlong h, jint s) { Vid *v = (Vid *)h; if (!v || s < 0 || s >= SLOTS) return; std::lock_guard<std::mutex> l(v->m); av_frame_free(&v->slot[s]); }
VF(void, nFlush, jlong h) { Vid *v = (Vid *)h; if (v) avcodec_flush_buffers(v->c); }
VF(void, nRelease, jlong h) { freeVid(env, (Vid *)h); }
static void cp(uint8_t *d, int ds, const uint8_t *s, int ss, int w, int h) { for (int y = 0; y < h; y++) memcpy(d + (ptrdiff_t)y * ds, s + (ptrdiff_t)y * ss, w); }
VF(jint, nRender, jlong h, jint s, jobject surface) {
  Vid *v = (Vid *)h; if (!v || s < 0 || s >= SLOTS) return -1; std::lock_guard<std::mutex> l(v->m); AVFrame *f = v->slot[s]; if (!f) return -1;
  if (!v->win || !env->IsSameObject(v->surf, surface)) { dropWin(env, v); v->win = ANativeWindow_fromSurface(env, surface); if (!v->win) return -1; v->surf = env->NewGlobalRef(surface); }
  const int YV12 = 0x32315659; ANativeWindow_Buffer b;
  for (int essai = 0; essai < 2; essai++) {
    int fmt = v->rgba ? WINDOW_FORMAT_RGBA_8888 : YV12;
    if (v->ww != f->width || v->wh != f->height || v->wf != fmt) { if (ANativeWindow_setBuffersGeometry(v->win, f->width, f->height, fmt)) { if (!v->rgba) { v->rgba = true; continue; } return -1; } v->ww = f->width; v->wh = f->height; v->wf = fmt; }
    if (ANativeWindow_lock(v->win, &b, nullptr) || !b.bits) { if (!v->rgba) { v->rgba = true; continue; } return -1; }
    if (b.format != fmt && !v->rgba) { ANativeWindow_unlockAndPost(v->win); v->rgba = true; continue; }
    int w = f->width < b.width ? f->width : b.width, hh = f->height < b.height ? f->height : b.height;
    if (v->rgba) { v->rgb = sws_getCachedContext(v->rgb, f->width, f->height, AV_PIX_FMT_YUV420P, w, hh, AV_PIX_FMT_RGBA, SWS_FAST_BILINEAR, nullptr, nullptr, nullptr);
      uint8_t *d[4] = {(uint8_t *)b.bits}; int ls[4] = {b.stride * 4}; if (v->rgb) sws_scale(v->rgb, f->data, f->linesize, 0, f->height, d, ls); }
    else { int ys = b.stride, cs = ((ys / 2) + 15) & ~15, ch = (b.height + 1) / 2; uint8_t *y = (uint8_t *)b.bits, *pv = y + (ptrdiff_t)ys * b.height, *pu = pv + (ptrdiff_t)cs * ch;
      cp(y, ys, f->data[0], f->linesize[0], w, hh); cp(pv, cs, f->data[2], f->linesize[2], (w + 1) / 2, (hh + 1) / 2); cp(pu, cs, f->data[1], f->linesize[1], (w + 1) / 2, (hh + 1) / 2); }
    return ANativeWindow_unlockAndPost(v->win) ? -1 : 0; }
  return -1; }

/* ---------------- ouverture de fichiers ---------------- */
struct Dmx { AVFormatContext *fc = nullptr; AVIOContext *io = nullptr; AVBSFContext **bsf = nullptr; AVPacket *p = nullptr; bool pend = false; JNIEnv *env = nullptr; jobject cb = nullptr; jmethodID rd = nullptr, sk = nullptr; int64_t start = 0; std::string js; bool failed = false; };
static int ioRead(void *o, uint8_t *buf, int n) { Dmx *d = (Dmx *)o; if (d->failed) return AVERROR_EXIT; jobject b = d->env->NewDirectByteBuffer(buf, n); if (!b) return AVERROR(ENOMEM);
  int r = d->env->CallIntMethod(d->cb, d->rd, b, n); d->env->DeleteLocalRef(b); if (d->env->ExceptionCheck()) { d->env->ExceptionClear(); d->failed = true; return AVERROR_EXIT; } if (r == -2) { d->failed = true; return AVERROR_EXIT; } return r <= 0 ? AVERROR_EOF : r; }
static int64_t ioSeek(void *o, int64_t pos, int wh) { Dmx *d = (Dmx *)o; if (d->failed) return AVERROR_EXIT; jlong r = d->env->CallLongMethod(d->cb, d->sk, (jlong)pos, (jint)((wh & AVSEEK_SIZE) ? 9 : (wh & 3))); if (d->env->ExceptionCheck()) { d->env->ExceptionClear(); d->failed = true; return AVERROR_EXIT; } return r < 0 ? AVERROR(EIO) : r; }
static int intr(void *o) { return ((Dmx *)o)->failed ? 1 : 0; }
static void closeD(JNIEnv *env, Dmx *d) { if (!d) return; d->env = env; if (d->bsf) { for (unsigned i = 0; i < d->fc->nb_streams; i++) av_bsf_free(&d->bsf[i]); av_free(d->bsf); }
  if (d->fc) avformat_close_input(&d->fc); if (d->io) { av_freep(&d->io->buffer); avio_context_free(&d->io); } av_packet_free(&d->p); if (d->cb) env->DeleteGlobalRef(d->cb); delete d; }
static void esc(std::string &o, const char *s) { for (; s && *s; s++) { unsigned char c = *s; if (c == '"' || c == '\\') { o += '\\'; o += c; } else if (c >= 32 && c < 127) o += c; } }

extern "C" JNIEXPORT jstring JNICALL Java_app_pluniz_player_FfDemux_nProbe(JNIEnv *env, jclass, jbyteArray head, jint n) {
  uint8_t *b = (uint8_t *)av_mallocz(n + AVPROBE_PADDING_SIZE); if (!b) return nullptr; env->GetByteArrayRegion(head, 0, n, (jbyte *)b);
  AVProbeData pd = {}; pd.buf = b; pd.buf_size = n; pd.filename = ""; int score = 0; const AVInputFormat *f = av_probe_input_format3(&pd, 1, &score); av_free(b);
  return f && score > AVPROBE_SCORE_RETRY ? env->NewStringUTF(f->name) : nullptr; }

DF(jlong, nOpen, jobject cb, jboolean seekable, jboolean live) {
  Dmx *d = new Dmx(); d->env = env; d->cb = env->NewGlobalRef(cb); jclass k = env->GetObjectClass(cb); d->rd = env->GetMethodID(k, "ioRead", "(Ljava/nio/ByteBuffer;I)I"); d->sk = env->GetMethodID(k, "ioSeek", "(JI)J");
  const int BS = 65536; uint8_t *buf = (uint8_t *)av_malloc(BS); d->io = avio_alloc_context(buf, BS, 0, d, ioRead, nullptr, seekable ? ioSeek : nullptr); if (!d->io) { closeD(env, d); return 0; } d->io->seekable = seekable ? AVIO_SEEKABLE_NORMAL : 0;
  d->fc = avformat_alloc_context(); d->fc->pb = d->io; d->fc->flags |= AVFMT_FLAG_CUSTOM_IO | AVFMT_FLAG_GENPTS; d->fc->interrupt_callback = {intr, d}; d->fc->probesize = live ? 1500000 : 5000000; d->fc->max_analyze_duration = (live ? 2 : 5) * AV_TIME_BASE;
  int r = avformat_open_input(&d->fc, "", nullptr, nullptr); if (r < 0) { LOGE("ouverture %d", r); d->fc = nullptr; closeD(env, d); return 0; }
  r = avformat_find_stream_info(d->fc, nullptr); if (d->failed) { closeD(env, d); return 0; }
  d->p = av_packet_alloc(); d->bsf = (AVBSFContext **)av_calloc(d->fc->nb_streams ? d->fc->nb_streams : 1, sizeof(void *)); d->start = d->fc->start_time == AV_NOPTS_VALUE ? 0 : d->fc->start_time;
  std::string &j = d->js; j = "{\"f\":\""; esc(j, d->fc->iformat->name); j += "\",\"dur\":" + std::to_string(d->fc->duration == AV_NOPTS_VALUE || d->fc->duration <= 0 ? -1 : (long long)d->fc->duration) + ",\"s\":[";
  int vid = av_find_best_stream(d->fc, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
  for (unsigned i = 0; i < d->fc->nb_streams; i++) { AVStream *s = d->fc->streams[i]; AVCodecParameters *c = s->codecpar; const char *bn = nullptr;
    if (c->codec_id == AV_CODEC_ID_H264) bn = "h264_mp4toannexb"; else if (c->codec_id == AV_CODEC_ID_HEVC) bn = "hevc_mp4toannexb"; else if (c->codec_id == AV_CODEC_ID_MPEG4) bn = "mpeg4_unpack_bframes";
    if (bn) { const AVBitStreamFilter *bf = av_bsf_get_by_name(bn); AVBSFContext *bc = nullptr; if (bf && av_bsf_alloc(bf, &bc) >= 0) { avcodec_parameters_copy(bc->par_in, c); bc->time_base_in = s->time_base; if (av_bsf_init(bc) < 0) av_bsf_free(&bc); else c = bc->par_out; } d->bsf[i] = bc; }
    const char *t = c->codec_type == AVMEDIA_TYPE_VIDEO ? ((s->disposition & AV_DISPOSITION_ATTACHED_PIC) || (int)i != vid ? "x" : "v") : c->codec_type == AVMEDIA_TYPE_AUDIO ? "a" : c->codec_type == AVMEDIA_TYPE_SUBTITLE ? "t" : "x"; if (*t == 'x') s->discard = AVDISCARD_ALL;
    const AVCodec *dec = avcodec_find_decoder(c->codec_id); AVDictionaryEntry *lg = av_dict_get(s->metadata, "language", nullptr, 0); AVRational sar = av_guess_sample_aspect_ratio(d->fc, s, nullptr); AVRational fr = s->avg_frame_rate;
    if (i) j += ","; j += "{\"t\":\""; j += t; j += "\",\"c\":\""; esc(j, avcodec_get_name(c->codec_id)); j += "\",\"d\":\""; esc(j, dec ? dec->name : ""); j += "\",\"l\":\""; esc(j, lg ? lg->value : ""); j += "\"";
    char q[400]; snprintf(q, sizeof q, ",\"w\":%d,\"h\":%d,\"sr\":%d,\"ch\":%d,\"ba\":%d,\"br\":%lld,\"bits\":%d,\"tag\":%d,\"par\":%.4f,\"fps\":%.3f,\"x\":%d}", c->width, c->height, c->sample_rate, c->ch_layout.nb_channels, c->block_align, (long long)c->bit_rate, c->bits_per_coded_sample, (int)c->codec_tag,
      sar.num > 0 && sar.den > 0 ? av_q2d(sar) : 1.0, fr.num > 0 && fr.den > 0 ? av_q2d(fr) : 0.0, c->extradata_size); j += q; }
  j += "]}"; return (jlong)d; }
DF(jstring, nInfo, jlong h) { return env->NewStringUTF(((Dmx *)h)->js.c_str()); }
DF(jbyteArray, nExtra, jlong h, jint i) { Dmx *d = (Dmx *)h; AVCodecParameters *c = d->bsf[i] ? d->bsf[i]->par_out : d->fc->streams[i]->codecpar; jbyteArray a = env->NewByteArray(c->extradata_size); if (a && c->extradata_size) env->SetByteArrayRegion(a, 0, c->extradata_size, (jbyte *)c->extradata); return a; }
/* retour : taille du paquet ; -1 = fin ; -2 = coupure réseau ; -3 = tampon trop petit (m[3] = taille voulue). m = {piste, pts µs, clé, taille, durée µs} */
DF(jint, nPacket, jlong h, jobject dst, jint cap, jlongArray meta) {
  Dmx *d = (Dmx *)h; d->env = env; d->io->eof_reached = 0; d->io->error = 0; d->failed = false;
  while (!d->pend) { int r = -1; bool got = false;
    for (unsigned i = 0; i < d->fc->nb_streams && !got; i++) if (d->bsf[i]) { r = av_bsf_receive_packet(d->bsf[i], d->p); if (r >= 0) { d->p->stream_index = (int)i; got = true; } }
    if (got) { d->pend = true; break; }
    r = av_read_frame(d->fc, d->p); if (d->failed) { av_packet_unref(d->p); return -2; } if (r < 0) return r == AVERROR(EAGAIN) ? 0 : -1;
    int i = d->p->stream_index; if (d->fc->streams[i]->discard >= AVDISCARD_ALL || d->p->size <= 0) { av_packet_unref(d->p); continue; }
    if (d->bsf[i]) { if (av_bsf_send_packet(d->bsf[i], d->p) < 0) av_packet_unref(d->p); continue; }
    d->pend = true; }
  AVPacket *p = d->p; AVStream *s = d->fc->streams[p->stream_index]; int64_t t = p->pts != AV_NOPTS_VALUE ? p->pts : p->dts; AVRational us = {1, 1000000};
  jlong m[5] = {p->stream_index, t == AV_NOPTS_VALUE ? INT64_MIN : (jlong)(av_rescale_q(t, s->time_base, us) - d->start), (p->flags & AV_PKT_FLAG_KEY) ? 1 : 0, p->size, p->duration > 0 ? (jlong)av_rescale_q(p->duration, s->time_base, us) : 0}; env->SetLongArrayRegion(meta, 0, 5, m);
  if (p->size > cap) return -3; uint8_t *o = (uint8_t *)env->GetDirectBufferAddress(dst); memcpy(o, p->data, p->size); int n = p->size; av_packet_unref(p); d->pend = false; return n; }
DF(jint, nSeek, jlong h, jlong us) { Dmx *d = (Dmx *)h; d->env = env; d->failed = false; d->io->eof_reached = 0; d->io->error = 0; if (d->pend) { av_packet_unref(d->p); d->pend = false; }
  for (unsigned i = 0; i < d->fc->nb_streams; i++) if (d->bsf[i]) av_bsf_flush(d->bsf[i]);
  int r = av_seek_frame(d->fc, -1, us + d->start, AVSEEK_FLAG_BACKWARD); if (r < 0 && !d->failed) r = av_seek_frame(d->fc, -1, us + d->start, AVSEEK_FLAG_ANY); return d->failed ? -2 : r; }
DF(void, nClose, jlong h) { closeD(env, (Dmx *)h); }
