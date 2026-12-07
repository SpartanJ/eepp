#!/bin/bash
set -euo pipefail

# Ubuntu 20.04 has no libdecor package. Allow SDL to load it on newer desktops.
if pkg-config --exists libdecor-0; then
    exit 0
fi
if apt-cache show libdecor-0-dev >/dev/null 2>&1; then
    sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y libdecor-0-dev
    exit 0
fi
version=0.2.5
archive="libdecor-$version.tar.gz"
sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y meson ninja-build libcairo2-dev libpango1.0-dev
wget --timeout=60 --tries=2 -O "$archive" \
    "https://gitlab.freedesktop.org/libdecor/libdecor/-/archive/$version/$archive"
echo "39c109a9a7eae943ba34d18a282c447d5729f9c486c8bc05ea305e4acd341522  $archive" | sha256sum -c -
tar -xzf "$archive"
meson setup "libdecor-$version/build" "libdecor-$version" --prefix=/usr/local \
    -Ddemo=false -Dgtk=disabled
ninja -C "libdecor-$version/build"
sudo ninja -C "libdecor-$version/build" install
