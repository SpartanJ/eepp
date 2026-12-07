#!/bin/bash
set -euo pipefail

# Configure and build the upstream release used by the Windows SDK as well.
# The caller supplies the build directory and any platform-specific CMake options.
ROOT_DIR=$(cd "$(dirname "$0")/../.." && pwd)
SDL_VERSION=$(awk -F '"' '/^remote_sdl3_version_number =/ { print $2; exit }' "$ROOT_DIR/premake5.lua")
BUILD_DIR=$1
shift
INSTALL=false
if [ "${1:-}" = --install ]; then
	INSTALL=true
	shift
fi
SOURCE_DIR="$BUILD_DIR/SDL3-$SDL_VERSION"
mkdir -p "$BUILD_DIR"
if [ ! -f "$SOURCE_DIR/CMakeLists.txt" ]; then
	bash "$ROOT_DIR/projects/linux/scripts/download_sdl.sh" 3 "$SDL_VERSION" "$BUILD_DIR/SDL3.zip"
	unzip -q -o "$BUILD_DIR/SDL3.zip" -d "$BUILD_DIR"
	rm -f "$BUILD_DIR/SDL3.zip"
fi

cmake -S "$SOURCE_DIR" -B "$SOURCE_DIR/build" \
	-DCMAKE_BUILD_TYPE=Release -DSDL_SHARED=ON -DSDL_STATIC=OFF \
	-DSDL_TEST_LIBRARY=OFF -DSDL_TESTS=OFF "$@"
JOBS=$(nproc 2>/dev/null || getconf _NPROCESSORS_ONLN 2>/dev/null || sysctl -n hw.ncpu)
cmake --build "$SOURCE_DIR/build" --config Release --parallel "$JOBS"
if $INSTALL; then
	cmake --install "$SOURCE_DIR/build" --config Release
fi
