#!/bin/bash
# Relie FFmpeg (partagé) à Pluniz : libffmpegJNI.so. Puis copie les .so dans l'appli.
set -e
H=$(cd "$(dirname "$0")"; pwd); B=${FFB:-/home/claude/ffb}; T=$B/android-ndk-r27c/toolchains/llvm/prebuilt/linux-x86_64/bin
for ABI in ${@:-arm64-v8a armeabi-v7a}; do case $ABI in arm64-v8a) TR=aarch64-linux-android21;; armeabi-v7a) TR=armv7a-linux-androideabi21;; x86_64) TR=x86_64-linux-android21;; esac
O=$B/out/$ABI; D=$H/../app/src/main/jniLibs/$ABI; [ $ABI = x86_64 ] && D=$H/../app/src/x86/jniLibs/$ABI; mkdir -p $D
$T/$TR-clang++ -std=c++17 -O2 -fPIC -shared -static-libstdc++ -fno-exceptions -fvisibility=hidden -I$O/include $H/ffmpeg_jni.cc $H/plz_ff.cc -L$O/lib -lavformat -lavcodec -lswresample -lswscale -lavutil -landroid -llog -Wl,-z,max-page-size=16384 -Wl,-soname,libffmpegJNI.so -Wl,--no-undefined -o $D/libffmpegJNI.so
$T/llvm-strip --strip-unneeded $D/libffmpegJNI.so; cp $O/lib/lib{avformat,avcodec,swresample,swscale,avutil}.so $D/; du -ch $D/*.so | tail -1; $T/llvm-readelf -d $D/libffmpegJNI.so | grep NEEDED | tr '\n' ' '; echo $ABI; done
