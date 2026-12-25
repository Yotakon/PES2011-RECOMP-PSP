#!/bin/bash
# Compila de FFmpeg solo lo que usa el port (decodificadores H.264, ATRAC3 y ATRAC3plus, y libswscale)
# como bibliotecas estáticas para Android, en configuración LGPL. Tomado de la base upstream.
# Uso: ABI=arm64-v8a|x86_64 tools/android_ffmpeg.sh   -> build/ffmpeg-$ABI/{include,lib}
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
VER=7.1.1
ABI="${ABI:-arm64-v8a}"
if [ "$ABI" = x86_64 ]; then ARCH=x86_64; TRIPLE=x86_64-linux-android30; EXTRA=--disable-x86asm; else ARCH=aarch64; TRIPLE=aarch64-linux-android30; EXTRA=; fi
NDK="${ANDROID_NDK_HOME:?falta ANDROID_NDK_HOME}"
TC="$(ls -d "$NDK"/toolchains/llvm/prebuilt/*/ | head -1)"; TC="${TC%/}"
SRC="$ROOT/build/ffmpeg-$VER"
OUT="$ROOT/build/ffmpeg-$ABI"
[ -f "$OUT/lib/libavcodec.a" ] && exit 0
mkdir -p "$ROOT/build"
if [ ! -d "$SRC" ]; then
    curl -sSfL "https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz" -o "$SRC.tar.xz"
    tar -xf "$SRC.tar.xz" -C "$ROOT/build"
fi
mkdir -p "$ROOT/build/ffmpeg-obj-$ABI"
cd "$ROOT/build/ffmpeg-obj-$ABI"
"$SRC/configure" --prefix="$OUT" --target-os=android --arch=$ARCH --enable-cross-compile \
    --cc="$TC/bin/$TRIPLE-clang" --cxx="$TC/bin/$TRIPLE-clang++" \
    --nm="$TC/bin/llvm-nm" --ar="$TC/bin/llvm-ar" --ranlib="$TC/bin/llvm-ranlib" --strip="$TC/bin/llvm-strip" \
    --sysroot="$TC/sysroot" \
    --disable-everything --disable-programs --disable-doc --disable-network --disable-debug \
    --disable-avdevice --disable-avformat --disable-avfilter --disable-swresample \
    --enable-swscale --enable-decoder=h264 --enable-decoder=atrac3 --enable-decoder=atrac3p \
    --enable-parser=h264 --enable-static --disable-shared --enable-pic $EXTRA
make -j"$(nproc)"
make install
