#!/bin/bash
# Install the pinned UCRT cross tools in an empty directory on Linux.
set -euo pipefail

variant=$1
destination=$(realpath -m -- "$2")
script_dir=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$destination"
if [[ -n "$(find "$destination" -mindepth 1 -maxdepth 1 -print -quit)" ]]; then
  echo "Select an empty toolchain directory: $destination" >&2
  exit 1
fi
downloads=$(mktemp -d)
trap 'rm -rf -- "$downloads"' EXIT
notices="$destination/notices"
mkdir -p "$notices"

fetch() {
  local url=$1 expected=$2 file=$3
  curl -fsSL --retry 3 -o "$file" "$url"
  echo "$expected  $file" | sha256sum -c
}

case "$variant" in
  gcc-ucrt64)
    while read -r checksum path; do
      [[ -n "$checksum" && "$checksum" != \#* ]] || continue
      archive="$downloads/${path##*/}"
      fetch "https://deb.debian.org/debian/$path" "$checksum" "$archive"
      ar p "$archive" data.tar.xz | tar -xJf - -C "$destination"
    done < "$script_dir/sdk-toolchains.lock"
    fetch "https://raw.githubusercontent.com/gcc-mirror/gcc/releases/gcc-14.2.0/COPYING3" \
      8ceb4b9ee5adedde47b31e975c1d90c73ad27b6b165a1dcd80c7c545eb65b903 "$notices/GPL-3.0.txt"
    gcc_docs="$destination/usr/share/doc/gcc-mingw-w64-base"
    cp "$gcc_docs/copyright" "$notices/GCC.txt"
    cp "$destination/usr/share/doc/mingw-w64-ucrt64-dev/copyright" "$notices/MinGW-w64.txt"
    cat > "$notices/runtime-sources.txt" <<'EOF'
The Windows runtime DLLs are from the pinned Debian 13 cross toolchain.
Corresponding source and build recipes:
  GCC: https://sources.debian.org/src/gcc-14/14.2.0-19/
  GCC cross build: https://sources.debian.org/src/gcc-mingw-w64/27/
  MinGW-w64 (including winpthreads): https://sources.debian.org/src/mingw-w64/12.0.0-5/
EOF
    ;;
  llvm-mingw-ucrt)
    release=20250826
    archive="llvm-mingw-$release-ucrt-ubuntu-22.04-x86_64.tar.xz"
    fetch "https://github.com/mstorsjo/llvm-mingw/releases/download/$release/$archive" \
      764306a271b75b01fd0e86873e28d081373c2b4eeb1efecab30e9455728740ca "$downloads/$archive"
    tar -xf "$downloads/$archive" --strip-components=1 -C "$destination"
    cp "$destination/LICENSE.TXT" "$notices/LLVM.txt"
    ;;
  *)
    echo "Unknown UCRT toolchain: $variant" >&2
    exit 1
    ;;
esac
