#!/bin/bash
# Pluniz — FFmpeg 7.1.2 + dav1d 1.5.1, SANS option GPL ni « nonfree » : licence LGPL 2.1 (FFmpeg) et BSD-2 (dav1d).
# Bibliothèques partagées (.so séparées, remplaçables), non modifiées.
set -e
B=$(cd "$(dirname "$0")"; pwd); T=$B/android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64/bin; ABI=$1
case $ABI in
 arm64-v8a) TR=aarch64-linux-android21; AR=aarch64; CPU=armv8-a; FAM=aarch64; X="--enable-neon";;
 armeabi-v7a) TR=armv7a-linux-androideabi21; AR=arm; CPU=armv7-a; FAM=arm; X="--enable-neon --enable-thumb"; EC="-mfpu=neon -mfloat-abi=softfp";;
 x86_64) TR=x86_64-linux-android21; AR=x86_64; CPU=x86-64; FAM=x86_64; X="";;
esac
O=$B/out/$ABI; mkdir -p $O $B/w/$ABI
cat > $B/w/$ABI/cross.txt <<C
[binaries]
c = '$T/$TR-clang'
cpp = '$T/$TR-clang++'
ar = '$T/llvm-ar'
strip = '$T/llvm-strip'
nasm = '/usr/bin/nasm'
[host_machine]
system = 'android'
cpu_family = '$FAM'
cpu = '$FAM'
endian = 'little'
C
[ -f $O/lib/libdav1d.a ] || { rm -rf $B/w/$ABI/d; meson setup $B/w/$ABI/d $B/dav1d-1.5.1 --cross-file $B/w/$ABI/cross.txt --prefix=$O --libdir=lib --default-library=static --buildtype=release -Denable_tools=false -Denable_tests=false >/dev/null; ninja -C $B/w/$ABI/d install >/dev/null; }
VD=h264,hevc,vp8,vp9,libdav1d,vp6,vp6a,vp6f,mpeg1video,mpeg2video,mpegvideo,mpeg4,msmpeg4v1,msmpeg4v2,msmpeg4v3,wmv1,wmv2,wmv3,vc1,mjpeg,theora,h263,h263i,h263p,flv,cinepak
AD=aac,aac_latm,mp1float,mp2float,mp3float,mp1,mp2,mp3,ac3,eac3,dca,truehd,mlp,flac,alac,vorbis,opus,wmav1,wmav2,wmapro,wmalossless,wmavoice,amrnb,amrwb,adpcm_ms,adpcm_ima_wav,adpcm_swf,nellymoser,speex,pcm_alaw,pcm_mulaw,pcm_s8,pcm_u8,pcm_s16le,pcm_s16be,pcm_s24le,pcm_s24be,pcm_s32le,pcm_s32be,pcm_f32le,pcm_f32be,pcm_f64le,pcm_bluray,pcm_dvd
DM=mov,matroska,avi,mpegts,mpegps,flv,live_flv,asf,asf_o,ogg,mp3,aac,flac,wav,w64,aiff,au,ac3,eac3,dts,dtshd,truehd,mlp,amr,h264,hevc,m4v,mpegvideo,vc1,vc1t,ivf,obu,ape,caf
cd $B/w/$ABI; mkdir -p f; cd f
PKG_CONFIG_PATH=$O/lib/pkgconfig PKG_CONFIG_LIBDIR=$O/lib/pkgconfig $B/FFmpeg-n7.1.2/configure --prefix=$O --target-os=android --arch=$AR --cpu=$CPU --enable-cross-compile \
 --cc=$T/$TR-clang --cxx=$T/$TR-clang++ --ar=$T/llvm-ar --nm=$T/llvm-nm --ranlib=$T/llvm-ranlib --strip=$T/llvm-strip --pkg-config=pkg-config $X \
 --enable-shared --disable-static --enable-pic --disable-everything --disable-autodetect --disable-programs --disable-doc --disable-network --disable-avdevice --disable-avfilter --disable-postproc --disable-debug --disable-gpl --disable-nonfree \
 --enable-zlib --enable-libdav1d --enable-swscale --enable-swresample --enable-avformat --enable-decoder=$VD,$AD --enable-demuxer=$DM --enable-parsers --enable-bsf=h264_mp4toannexb,hevc_mp4toannexb,aac_adtstoasc,mpeg4_unpack_bframes,vp9_superframe_split,extract_extradata,null \
 --extra-cflags="$EC" --extra-ldflags="-Wl,-z,max-page-size=16384 -Wl,--build-id=none" > conf.log 2>&1 || { tail -20 conf.log ffbuild/config.log; exit 1; }
grep -i "^License" conf.log
make -j2 > make.log 2>&1 || { grep -m8 -i "error" make.log; exit 1; }
make install >/dev/null 2>&1; $T/llvm-strip --strip-unneeded $O/lib/*.so; ls -la $O/lib/*.so
