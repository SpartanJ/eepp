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
# The commit of the tag. GitLab generates /-/archive/ tarballs on demand and their bytes change,
# so a checksum of one breaks without any change to the source; the commit does not.
commit=149c6f0b05663aaa69fdf7f94be2483776d1a311
sudo env DEBIAN_FRONTEND=noninteractive apt-get install -y meson ninja-build libcairo2-dev libpango1.0-dev
git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$version" \
    https://gitlab.freedesktop.org/libdecor/libdecor.git "libdecor-$version"
actual=$(git -C "libdecor-$version" rev-parse HEAD)
if [ "$actual" != "$commit" ]; then
    echo "libdecor $version is commit $actual, expected $commit" >&2
    exit 1
fi
meson setup "libdecor-$version/build" "libdecor-$version" --prefix=/usr/local \
    -Ddemo=false -Dgtk=disabled
ninja -C "libdecor-$version/build"
sudo ninja -C "libdecor-$version/build" install
