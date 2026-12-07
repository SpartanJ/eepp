#!/bin/bash
set -euo pipefail

# Use the same SDL3 release as the Windows SDK build.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/../../.." && pwd)"
SDL_VERSION="$(awk -F '"' '/^remote_sdl3_version_number =/ { print $2; exit }' "$ROOT_DIR/premake5.lua")"
KEEP_BUILD=false
ARCH_SUFFIX=
INSTALL_PREFIX=/usr/local
BUILD_DIR="$ROOT_DIR/sdl3_build"
CMAKE_ARGS=()
BUILD_DEPS=(build-essential cmake pkg-config unzip wget libwayland-bin wayland-protocols)
for arg in "$@"; do
	case "$arg" in
		--keep-build) KEEP_BUILD=true ;;
	--aarch64)
		ARCH_SUFFIX=:arm64
		BUILD_DEPS+=(gcc-aarch64-linux-gnu g++-aarch64-linux-gnu)
		INSTALL_PREFIX=/usr
		BUILD_DIR="$ROOT_DIR/sdl3_build_aarch64"
		CMAKE_ARGS+=(
			-DCMAKE_SYSTEM_NAME=Linux -DCMAKE_SYSTEM_PROCESSOR=aarch64
			-DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++
			-DCMAKE_INSTALL_LIBDIR=lib/aarch64-linux-gnu
		)
		export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
		;;
		*) echo "Unknown option: $arg" >&2; exit 1 ;;
	esac
done

sudo apt-get update
SDL_DEPS=(libasound2-dev libdbus-1-dev libdrm-dev libegl1-mesa-dev libgbm-dev
	libgl1-mesa-dev libgles2-mesa-dev libibus-1.0-dev libpulse-dev libsndio-dev
	libudev-dev libwayland-dev libx11-dev libxcursor-dev libxcb1-dev libxcb-xkb-dev
	libxext-dev libxfixes-dev libxi-dev libxkbcommon-dev libxkbcommon-x11-dev
	libxrandr-dev libxss-dev libxtst-dev)
if [ -n "$ARCH_SUFFIX" ]; then
	SDL_DEPS+=(libdecor-0-dev)
fi
if apt-cache show "libpipewire-0.3-dev$ARCH_SUFFIX" >/dev/null 2>&1; then
	SDL_DEPS+=(libpipewire-0.3-dev)
fi
sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y "${BUILD_DEPS[@]}" "${SDL_DEPS[@]/%/$ARCH_SUFFIX}"
if [ -z "$ARCH_SUFFIX" ]; then
	mkdir -p "$BUILD_DIR"
	(cd "$BUILD_DIR" && bash "$SCRIPT_DIR/install_libdecor.sh")
fi

bash "$ROOT_DIR/projects/scripts/build-sdl3.sh" "$BUILD_DIR" \
	-DCMAKE_INSTALL_PREFIX="$INSTALL_PREFIX" -DSDL_X11=ON -DSDL_WAYLAND=ON \
	-DSDL_WAYLAND_SHARED=ON -DSDL_WAYLAND_LIBDECOR_SHARED=ON \
	"${CMAKE_ARGS[@]}"
sudo cmake --install "$BUILD_DIR/SDL3-$SDL_VERSION/build" --config Release
sudo ldconfig

if [ "$KEEP_BUILD" = false ]; then
	rm -rf "$BUILD_DIR"
else
	echo "Keeping SDL3 build tree at: $BUILD_DIR"
fi
echo "SDL3 version $SDL_VERSION installed successfully."
