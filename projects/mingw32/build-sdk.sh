#!/bin/bash
set -euo pipefail

variant=$1 build_dir=$2 backend=$3 config=$4 premake_major=$5
shift 5
cd "$(dirname "$0")/../.."

make_args=()
for arg in "$@"; do
  case "$arg" in
    CC=* | CXX=* | AR=* | RANLIB=* | STRIP=* | DLLTOOL=* | AS=* | OBJDUMP=* | WINDRES=*)
      export "${arg%%=*}=${arg#*=}"
      ;;
    RESCOMP=*)
      export WINDRES="${arg#*=}"
      ;;
    *)
      make_args+=("$arg")
      ;;
  esac
done

if [[ "$config" != release_x86_64 || "$backend" != sdl3 ]]; then
  echo "Select --backend=sdl3 config=release_x86_64 for a Windows SDK build" >&2
  exit 1
fi

family=gcc
runtime=dynamic
case "$variant" in
  gcc-msvcrt)
    prefix=x86_64-w64-mingw32-
    gcc_suffix=
    if command -v "${prefix}gcc-posix" >/dev/null; then
      gcc_suffix=-posix
    fi
    runtime=static
    ;;
  gcc-ucrt64)
    prefix=x86_64-w64-mingw32ucrt-
    gcc_suffix=
    ;;
  llvm-mingw-ucrt)
    prefix=x86_64-w64-mingw32-
    family=clang
    ;;
  *)
    echo "Unknown Windows SDK toolchain: $variant" >&2
    exit 1
    ;;
esac

if [[ "$family" == gcc ]]; then
  : "${CC:=${prefix}gcc${gcc_suffix}}" "${CXX:=${prefix}g++${gcc_suffix}}"
  : "${AR:=${prefix}ar}" "${RANLIB:=${prefix}ranlib}" "${STRIP:=${prefix}strip}"
  : "${DLLTOOL:=${prefix}dlltool}" "${AS:=${prefix}as}" "${OBJDUMP:=${prefix}objdump}"
else
  : "${CC:=${prefix}clang}" "${CXX:=${prefix}clang++}"
  if ! compiler=$(type -P "$CXX"); then
    echo "$variant requires CXX ($CXX)" >&2
    exit 1
  fi
  tool_bin=$(dirname "$compiler")
  : "${AR:=$tool_bin/llvm-ar}" "${RANLIB:=$tool_bin/llvm-ranlib}" "${STRIP:=$tool_bin/llvm-strip}"
  : "${DLLTOOL:=$tool_bin/llvm-dlltool}" "${OBJDUMP:=$tool_bin/llvm-objdump}"
  : "${WINDRES:=$tool_bin/${prefix}windres}"
fi
: "${WINDRES:=${prefix}windres}"

tools=(CC CXX AR RANLIB STRIP DLLTOOL OBJDUMP WINDRES)
[[ "$family" != gcc ]] || tools+=(AS)
for tool in "${tools[@]}"; do
  if ! executable=$(type -P "${!tool}"); then
    echo "$variant requires $tool (${!tool})" >&2
    exit 1
  fi
  # Preserve the target wrapper's basename, including when it is a symlink.
  export "$tool=$(cd "$(dirname "$executable")" && pwd)/${executable##*/}"
done

for compiler in "$CC" "$CXX"; do
  macros=$("$compiler" -dM -E -x c -include _mingw.h - </dev/null)
  if [[ "$macros" != *"#define __MINGW64__ 1"* || "$macros" != *"#define __x86_64__ 1"* ]] ||
     { [[ "$variant" == gcc-msvcrt ]] && [[ "$macros" == *"#define _UCRT "* ]]; } ||
     { [[ "$variant" != gcc-msvcrt ]] && [[ "$macros" != *"#define _UCRT "* ]]; } ||
     { [[ "$family" == gcc ]] && [[ "$macros" == *"#define __clang__ 1"* ]]; } ||
     { [[ "$family" == clang ]] && [[ "$macros" != *"#define __clang__ 1"* ]]; }; then
    echo "$compiler does not target the Windows x86-64 $variant ABI" >&2
    exit 1
  fi
done

identity=$(
  printf '%s\n' "$variant x86_64 $backend"
  if [[ "$premake_major" == 4 ]]; then
    printf '%s\n' "Premake 4"
  fi
  for tool in "${tools[@]}"; do
    printf '%s=%s\n' "$tool" "${!tool}"
    "${!tool}" --version
  done
)
fingerprint=$(printf '%s' "$identity" | sha256sum)
build_dir=$(realpath -m -- "${build_dir:-obj/windows-sdk/$variant-x86_64-$backend-${fingerprint:0:16}}")
mkdir -p "$build_dir"
exec 9>"$build_dir/.build.lock"
flock 9
if [[ -f "$build_dir/toolchain.txt" ]]; then
  if [[ "$(<"$build_dir/toolchain.txt")" != "$identity" ]]; then
    echo "Build directory belongs to a different toolchain or Premake generator: $build_dir" >&2
    exit 1
  fi
elif [[ -n "$(find "$build_dir" -mindepth 1 -maxdepth 1 ! -name .build.lock -print -quit)" ]]; then
  echo "Select an empty build directory: $build_dir" >&2
  exit 1
fi
printf '%s\n' "$identity" > "$build_dir/toolchain.txt"
rm -f "$build_dir/sdk-build.json"
mkdir -p "$build_dir/bin/unit_tests"

premake="premake$premake_major"
if ! command -v "$premake" >/dev/null; then
  if [[ ! -x "./$premake" ]]; then
    echo "$premake is not available. Please install it." >&2
    exit 1
  fi
  premake="./$premake"
fi

sdl_version=$(sed -n 's/^remote_sdl3_version_number = "\(.*\)"$/\1/p' premake5.lua)
args=("--file=premake$premake_major.lua" --os=windows --with-backend=SDL3
      "--mingw-sdk-build-dir=$build_dir")
if [[ "$premake_major" == 4 ]]; then
  args+=("--mingw-sdk-toolchain=$variant")
  export EEPP_SDK_SDL_VERSION="$sdl_version"
  # Premake 4 uses an installed SDL3 development bundle. Keep it in the same
  # layout as Premake 5 so packaging can pick up the matching headers and DLL.
  deps="$build_dir/dependencies"
  sdl_dir="$deps/SDL3-$sdl_version"
  sdl_archive="SDL3-devel-$sdl_version-mingw.zip"
  sdl_target="$sdl_dir/x86_64-w64-mingw32"
  if [[ ! -f "$sdl_target/lib/libSDL3.dll.a" || ! -f "$sdl_target/bin/SDL3.dll" ||
        ! -f "$sdl_target/include/SDL3/SDL.h" ]]; then
    mkdir -p "$deps"
    curl -fsSL --retry 3 -o "$deps/$sdl_archive" \
      "https://github.com/libsdl-org/SDL/releases/download/release-$sdl_version/$sdl_archive"
    unzip -oq "$deps/$sdl_archive" -d "$deps"
  fi
  cp "$sdl_target/bin/SDL3.dll" "$build_dir/bin/"
  cp "$build_dir/bin/SDL3.dll" "$build_dir/bin/unit_tests/"
else
  args+=("--cc=$family" --windows-mingw-build)
  [[ "$runtime" != dynamic ]] || args+=(--mingw-sdk-dynamic-runtime)
fi
bash projects/mingw32/build_uiautomation.sh 64 "$CC" "$build_dir/libs/windows/x86_64/thirdparty" "$family"
"$premake" "${args[@]}" gmake

echo "Building $variant in $build_dir"
cache=${EEPP_COMPILER_CACHE:+$EEPP_COMPILER_CACHE }
if [[ "$premake_major" == 4 ]]; then
  # The wrapper accepts the same x86-64 release configuration for both generators.
  make_args=("${make_args[@]/#config=release_x86_64/config=release}")
fi
make -C "$build_dir/make/windows" "CC=$cache$CC" "CXX=$cache$CXX" "AR=$AR" \
  "RANLIB=$RANLIB" "RESCOMP=$WINDRES" "${make_args[@]}"

python3 - "$build_dir/sdk-build.json" "$variant" "$runtime" "$sdl_version" "$premake_major" <<'PY'
import json
import os
import subprocess
import sys
from pathlib import Path

output, variant, runtime, sdl, premake = sys.argv[1:]
cxx = os.environ["CXX"]
compiler_version = subprocess.check_output([cxx, "--version"], text=True).splitlines()[0]
manifest = {
    "variant": variant,
    "commit": subprocess.check_output(["git", "rev-parse", "HEAD"], text=True).strip(),
    "working_tree_modified": bool(subprocess.check_output(
        ["git", "status", "--porcelain", "--untracked-files=no"], text=True).strip()
    ),
    "architecture": "x86_64",
    "premake": int(premake),
    "compiler": compiler_version,
    "target": subprocess.check_output([cxx, "-dumpmachine"], text=True).strip(),
    "toolchain_version": os.environ.get("EEPP_SDK_TOOLCHAIN_VERSION") or compiler_version,
    "crt": "MSVCRT" if variant == "gcc-msvcrt" else "UCRT",
    "cpp_library": "libc++" if variant == "llvm-mingw-ucrt" else "libstdc++",
    "cpp_runtime_linkage": runtime,
    "sdl3_version": sdl,
    "tools": {tool: os.environ[tool] for tool in ("CXX", "STRIP", "OBJDUMP")},
}
Path(output).write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
PY
