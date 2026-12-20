#!/bin/sh
# Builds and checks the Linux release archive, aiwha-<version>-linux-x86_64.tar.gz, in <build folder>.
#
#     tools/release/build_linux.sh [<build folder>]
#
# Run from the source tree, on the oldest Ubuntu LTS that is still supported, so that the archive asks for an old glibc
# (22.04's 2.35); .github/workflows/release.yml runs it on GitHub's ubuntu-22.04. The packages it needs are the ones that
# workflow installs. The libraries a desktop may lack, or have too old, go into the archive: SDL3, OpenAL Soft and
# FFmpeg as shared libraries beside the program, libogg and libvorbis linked in. libc, libstdc++, OpenGL and the
# graphics driver come from the system.
set -eu

BUILD=${1:-build-release}
mkdir -p "$BUILD"
BUILD=$(cd "$BUILD" && pwd)

tools/release/build_ffmpeg.sh "$BUILD/ffmpeg"
cmake -S . -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DAIWHA_RELEASE=ON \
    -DCMAKE_PREFIX_PATH="$BUILD/ffmpeg"
cmake --build "$BUILD" --parallel
ctest --test-dir "$BUILD" --output-on-failure --timeout 120
rm -f "$BUILD"/aiwha-*-linux-x86_64.tar.gz
(cd "$BUILD" && cpack --config CPackConfig.cmake)
python3 tools/release/check_release.py "$BUILD"/aiwha-*-linux-x86_64.tar.gz
