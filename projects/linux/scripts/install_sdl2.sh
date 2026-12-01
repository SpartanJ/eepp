#!/bin/bash
set -euo pipefail

# Define SDL version and locate the shared downloader before changing directories.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SDL_VERSION="2.32.10"
ARCH="x86_64" # Default architecture for host
KEEP_BUILD=false

for arg in "$@"; do
	case "$arg" in
		--aarch64)
			ARCH="aarch64"
			;;
		--keep-build)
			KEEP_BUILD=true
			;;
		*)
			echo "Unknown option: $arg" >&2
			exit 1
			;;
	esac
done

install_dependencies() {
    local build_tools=(build-essential pkg-config unzip wget wayland-protocols)
    local sdl_libraries=(
        libasound2-dev libdbus-1-dev libegl1-mesa-dev libgl1-mesa-dev libgles2-mesa-dev
        libglu1-mesa-dev libibus-1.0-dev libpulse-dev libsndio-dev libudev-dev libwayland-dev
        libx11-dev libxcb1-dev libxcb-xkb-dev libxcursor-dev libxext-dev libxi-dev
        libxinerama-dev libxkbcommon-dev libxkbcommon-x11-dev libxrandr-dev libxss-dev
        libxt-dev libxv-dev libxxf86vm-dev
    )
    if [ "$ARCH" = "aarch64" ]; then
        build_tools+=(gcc-aarch64-linux-gnu g++-aarch64-linux-gnu)
        # Keep SDL libraries on the target architecture so their multiarch
        # dependencies do not need matching versions on both mirrors.
        sdl_libraries=("${sdl_libraries[@]/%/:arm64}" libdecor-0-dev:arm64)
    fi
    sudo apt-get update
    sudo apt-get install -y "${build_tools[@]}" "${sdl_libraries[@]}"
}

# Ubuntu 20.04 is the x86-64 release baseline and has no libdecor development package.
# Build libdecor there so the shipped SDL can dynamically load it on newer desktops.
install_libdecor() {
    if pkg-config --exists libdecor-0; then
        return
    fi
    if apt-cache show libdecor-0-dev >/dev/null 2>&1; then
        sudo apt-get install -y libdecor-0-dev
        return
    fi
    local version=0.2.5
    local archive="libdecor-$version.tar.gz"
    sudo apt-get install -y meson ninja-build libcairo2-dev libpango1.0-dev
    wget --timeout=60 --tries=2 -O "$archive" \
        "https://gitlab.freedesktop.org/libdecor/libdecor/-/archive/$version/$archive"
    echo "39c109a9a7eae943ba34d18a282c447d5729f9c486c8bc05ea305e4acd341522  $archive" | sha256sum -c -
    tar -xzf "$archive"
    meson setup "libdecor-$version/build" "libdecor-$version" --prefix=/usr/local \
        -Ddemo=false -Dgtk=disabled
    ninja -C "libdecor-$version/build"
    sudo ninja -C "libdecor-$version/build" install
}

# Function to configure for cross-compilation
configure_for_aarch64() {
    export CC=aarch64-linux-gnu-gcc
    export CXX=aarch64-linux-gnu-g++
    export AR=aarch64-linux-gnu-ar
    export RANLIB=aarch64-linux-gnu-ranlib
    export STRIP=aarch64-linux-gnu-strip
    export PKG_CONFIG_LIBDIR="${PKG_CONFIG_LIBDIR:-/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig}"
    ./configure --host=aarch64-linux-gnu --prefix=/usr --enable-video-x11 --enable-video-wayland --enable-wayland-shared --enable-libdecor --enable-libdecor-shared || exit
}

# Create a temporary directory for the SDL2 build
BUILD_DIR="$(pwd)/sdl2_build"
mkdir -p "$BUILD_DIR"
cd "$BUILD_DIR" || exit

# Install dependencies
install_dependencies
if [ "$ARCH" != "aarch64" ]; then
    install_libdecor
fi

# Download SDL2 source code
echo "Downloading SDL2 version ${SDL_VERSION}..."
bash "$SCRIPT_DIR/download_sdl.sh" 2 "$SDL_VERSION" SDL2.zip

# Unzip the SDL2 source code
echo "Extracting SDL2..."
unzip SDL2.zip || exit

# Enter the SDL2 directory
cd "SDL2-${SDL_VERSION}" || exit

# Configure the build (with optional cross-compilation)
if [ "$ARCH" == "aarch64" ]; then
    echo "Configuring SDL2 for aarch64 cross-compilation..."
    configure_for_aarch64
else
    echo "Configuring SDL2 for host system..."
    ./configure --enable-video-x11 --enable-video-wayland --enable-wayland-shared --enable-libdecor --enable-libdecor-shared || exit
fi

# Build and install SDL2
echo "Building SDL2 for ${ARCH}..."
make -j"$(nproc)"

echo "Installing SDL2..."
sudo make install || exit

# Clean up
# Update shared library cache
sudo ldconfig

# The zip is redundant once the source has been extracted.
rm -f "$BUILD_DIR/SDL2.zip"

if [ "$KEEP_BUILD" = false ]; then
    echo "Cleaning up..."
    cd "$BUILD_DIR/.." || exit
    rm -rf "$BUILD_DIR"
else
    echo "Keeping SDL2 build tree at: $BUILD_DIR"
fi

echo "SDL2 version ${SDL_VERSION} installed successfully for ${ARCH}!"
