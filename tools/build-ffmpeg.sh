#!/bin/bash
# Builds the ffmpeg.exe with x264 which the encode window uses.
#
# build-ffmpeg.sh <work dir>
#
# Uses the FFmpeg sources from subprojects/ffmpeg, the result is
# <work dir>/ffmpeg.exe and covered by the GPL version 3.
set -ex
src=$(cd "$(dirname "$0")/.." && pwd)
work=$1; [ -n "$work" ] || { echo "usage: $0 <work dir>"; exit 1; }
mkdir -p "$work"; cd "$work"; work=$PWD; prefix=$work/inst
host=x86_64-w64-mingw32

if [ ! -f "$prefix/lib/libx264.a" ]; then
	curl -sSLf -o x264.tar.bz2 https://code.videolan.org/videolan/x264/-/archive/stable/x264-stable.tar.bz2
	rm -rf x264-stable; tar xf x264.tar.bz2; cd x264-stable
	CC=$host-gcc-posix ./configure --host=$host --cross-prefix=$host- --prefix="$prefix" --enable-static --disable-cli --disable-opencl --extra-cflags="-static-libgcc"
	make -j"$(nproc)"; make install-lib-static; cd ..
fi

rm -rf ffmpeg-src; cp -r "$src/subprojects/ffmpeg" ffmpeg-src; cd ffmpeg-src; rm -rf .git
PKG_CONFIG_LIBDIR=$prefix/lib/pkgconfig ./configure --arch=x86_64 --target-os=mingw32 --cross-prefix=$host- --cc=$host-gcc-posix \
	--prefix="$prefix" --pkg-config=pkg-config --pkg-config-flags=--static \
	--enable-gpl --enable-version3 --enable-libx264 --disable-autodetect --disable-doc --disable-debug --disable-ffplay --disable-ffprobe \
	--disable-network --disable-devices --disable-hwaccels \
	--disable-encoders --enable-encoder=libx264,aac,flac,pcm_s16le,pcm_f32le,png,mjpeg,prores_ks,qtrle,gif \
	--disable-muxers --enable-muxer=mp4,matroska,mov,null,image2,rawvideo,wav,hash,framecrc,gif,pcm_f32le,pcm_s16le \
	--disable-filters --enable-filter=scale,format,fps,aresample,anull,null,trim,atrim,setpts,asetpts,aformat,copy,testsrc,sine,setparams,color,drawbox,palettegen,paletteuse,split,crop,pad,overlay,alphaextract,alphamerge,volume \
	--extra-ldflags=-static --enable-indev=lavfi --extra-cflags="-D_WIN32_WINNT=0x0601"
make -j"$(nproc)"
$host-strip -o "$work/ffmpeg.exe" ffmpeg.exe
