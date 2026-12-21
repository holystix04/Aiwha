#!/bin/sh
# Builds the FFmpeg that a release of Aiwha brings: shared libraries under the LGPL, with only what the PC
# release's movies need. Distributions ship FFmpeg under several sonames, some without the old codecs the movies use
# (MPEG-1 and MS-MPEG-4 video, MP2 and PCM sound in MPEG and AVI files), and the port needs FFmpeg 5.1 or newer.
#
#     tools/release/build_ffmpeg.sh <prefix> [<work folder>]
#     tools/release/build_ffmpeg.sh --windows <prefix> [<work folder>]
#
# Then configure the port with -DAIWHA_RELEASE=ON -DCMAKE_PREFIX_PATH=<prefix>, or for Windows with
# -DAIWHA_RELEASE=ON -DAIWHA_FFMPEG_DIR=<prefix>. --windows builds the DLLs on Linux with mingw-w64
# (x86_64-w64-mingw32-gcc, or the compiler CROSS_PREFIX names); they need only DLLs that Windows itself has. The source tarball is checked against
# its hash; it is the one FFmpeg signed with its release key. Its licence texts go to <prefix>/share/licenses/ffmpeg.
set -eu

VERSION=8.1.4
SHA256=8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac
URL="https://ffmpeg.org/releases/ffmpeg-$VERSION.tar.xz"

WINDOWS=
if [ "${1:-}" = --windows ]; then
    WINDOWS=1
    shift
fi
if [ $# -lt 1 ]; then
    echo "usage: $0 [--windows] <prefix> [<work folder>]" >&2
    exit 2
fi
mkdir -p "$1"
PREFIX=$(cd "$1" && pwd)
WORK=${2:-$PREFIX/src}
mkdir -p "$WORK"
WORK=$(cd "$WORK" && pwd)

TARBALL="$WORK/ffmpeg-$VERSION.tar.xz"
if [ ! -f "$TARBALL" ]; then
    curl -fsSL --retry 3 -o "$TARBALL.part" "$URL"
    mv "$TARBALL.part" "$TARBALL"
fi
echo "$SHA256  $TARBALL" | sha256sum -c -

rm -rf "$WORK/ffmpeg-$VERSION"
tar -xJf "$TARBALL" -C "$WORK"
cd "$WORK/ffmpeg-$VERSION"
# no --enable-gpl or --enable-nonfree: the build stays under the LGPL 2.1 or later. --disable-autodetect keeps out
# the build machine's other libraries (va-api, vdpau, xlib, zlib and so on), so the libraries need only libc and libm.
if [ -n "$WINDOWS" ]; then
    set -- --enable-cross-compile --cross-prefix="${CROSS_PREFIX:-x86_64-w64-mingw32-}" --arch=x86_64 --target-os=mingw32 \
        --enable-w32threads --disable-pthreads --extra-ldflags=-static-libgcc
else
    set --
fi
./configure "$@" \
    --prefix="$PREFIX" \
    --enable-shared --disable-static --enable-pic \
    --disable-programs --disable-doc --disable-avdevice --disable-avfilter --disable-network \
    --disable-autodetect --disable-everything \
    --enable-protocol=file \
    --enable-demuxer=avi,mpegps,mpegvideo \
    --enable-parser=mpegvideo,mpegaudio \
    --enable-decoder=mpeg1video,mpeg2video,msmpeg4v1,msmpeg4v2,msmpeg4v3,mp1,mp1float,mp2,mp2float,pcm_s16le,pcm_u8 \
    --enable-swscale --enable-swresample
make -j"$(nproc)"
make install
mkdir -p "$PREFIX/share/licenses/ffmpeg"
cp COPYING.LGPLv2.1 LICENSE.md "$PREFIX/share/licenses/ffmpeg/"
# what was built and how, for the release's licenses/README.txt
echo "$VERSION" > "$PREFIX/share/licenses/ffmpeg/VERSION"
grep '^FFMPEG_CONFIGURATION' ffbuild/config.mak | sed 's/^FFMPEG_CONFIGURATION=//' > "$PREFIX/share/licenses/ffmpeg/CONFIGURATION"
if [ -n "$WINDOWS" ]; then
    # make install strips the dlls and leaves the import libraries beside them, where the port's build looks in lib
    for name in avformat avcodec swscale swresample avutil; do
        mv "$PREFIX/bin/$name.lib" "$PREFIX/lib/$name.lib"
    done
fi
