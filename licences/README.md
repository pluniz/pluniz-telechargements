# Logiciels libres utilisés par Pluniz

| Logiciel | Licence | Source |
|---|---|---|
| FFmpeg 7.1.2 (non modifié, sans option GPL ni « nonfree », bibliothèques `.so` séparées) | LGPL 2.1 ou ultérieure | `FFmpeg-7.1.2-source.tar.xz` |
| dav1d 1.5.1 (non modifié) | BSD 2 clauses | `dav1d-1.5.1-source.tar.xz` |
| AndroidX Media3 1.5.0, AndroidX | Apache 2.0 | https://github.com/androidx/media |
| LibRtmp-Client-for-Android (Apache 2.0), avec librtmp (LGPL 2.1) | Apache 2.0 / LGPL 2.1 | https://github.com/ant-media/LibRtmp-Client-for-Android |
| ZXing, zxing-android-embedded | Apache 2.0 | https://github.com/zxing/zxing |

Fabrication : `build_ffmpeg_pluniz.sh <abi>` (NDK r27c), puis `build_jni.sh`.
