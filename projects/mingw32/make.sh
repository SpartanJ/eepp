#!/bin/bash
CALLER_DIR="$PWD"
cd "$(dirname "$0")" || exit

ARCH=32
BACKEND=sdl2
TOOLCHAIN=
BUILD_DIR=
PREMAKE=5
MAKE_ARGS=()
for i in "$@"; do
  case $i in
    config=*)
      CONFIG="${i#*=}"
      MAKE_ARGS+=("$i")
      ;;
    --backend=*)
      BACKEND="${i#*=}"
      ;;
    --toolchain=*)
      TOOLCHAIN="${i#*=}"
      if [[ -z "$TOOLCHAIN" ]]; then
        echo "--toolchain requires a variant" >&2
        exit 1
      fi
      ;;
    --build-dir=*)
      BUILD_DIR="${i#*=}"
      if [[ -z "$BUILD_DIR" ]]; then
        echo "--build-dir requires a directory" >&2
        exit 1
      fi
      [[ "$BUILD_DIR" == /* ]] || BUILD_DIR="$CALLER_DIR/$BUILD_DIR"
      ;;
    --premake=4 | --premake=5)
      PREMAKE="${i#*=}"
      ;;
    --premake=*)
      echo "--premake requires 4 or 5" >&2
      exit 1
      ;;
    *)
      MAKE_ARGS+=("$i")
      ;;
  esac
done
set -- "${MAKE_ARGS[@]}"

if [[ -n "$TOOLCHAIN" ]]; then
  exec bash ./build-sdk.sh "$TOOLCHAIN" "$BUILD_DIR" "${BACKEND,,}" "${CONFIG:-}" "$PREMAKE" "$@"
elif [[ -n "$BUILD_DIR" || "$PREMAKE" == 4 ]]; then
  echo "--build-dir and --premake=4 require --toolchain" >&2
  exit 1
fi

PREMAKE5_ARCH=
if [[ "$CONFIG" == *"x86_64"* ]]; then
  ARCH=64
elif [[ "$CONFIG" == *"arm64"* && "$(uname -m)" == "x86_64" ]]; then
  export CC="aarch64-w64-mingw32-gcc"
  export CXX="aarch64-w64-mingw32-g++"
  export AR="aarch64-w64-mingw32-ar"
  PREMAKE5_ARCH="--arch=arm64"

  if ! command -v aarch64-w64-mingw32-gcc &> /dev/null \
  || ! command -v aarch64-w64-mingw32-g++ &> /dev/null \
  || ! command -v aarch64-w64-mingw32-ar &> /dev/null
  then
    LLVM_MINGW_V="20241015"
    URL="https://github.com/mstorsjo/llvm-mingw/releases/download/$LLVM_MINGW_V/llvm-mingw-$LLVM_MINGW_V-ucrt-ubuntu-20.04-x86_64.tar.xz"
    FILE_NAME="llvm-mingw-$LLVM_MINGW_V-ucrt-ubuntu-20.04-x86_64"
    TAR_FILE_NAME="$FILE_NAME.tar.xz"
    RENAMED_FOLDER="llvm-mingw"
    BIN_PATH="$(pwd)/$RENAMED_FOLDER/bin"

    if [[ ! -f "$TAR_FILE_NAME" ]]; then
      echo "Downloading $TAR_FILE_NAME..."
      curl -LO "$URL" || { echo "Download failed!"; exit 1; }
    else
      echo "$TAR_FILE_NAME already exists. Skipping download."
    fi

    if [[ ! -d "$RENAMED_FOLDER" ]]; then
      echo "Extracting $TAR_FILE_NAME..."
      tar -xf "$TAR_FILE_NAME" || { echo "Extraction failed!"; exit 1; }
      mv "$FILE_NAME" "$RENAMED_FOLDER"
    else
      echo "$RENAMED_FOLDER directory already exists. Skipping extraction."
    fi

    export PATH="$PATH:$BIN_PATH"
    echo "Added $BIN_PATH to PATH."
  fi
fi

detect_backend_arg()
{
  if [[ "${BACKEND,,}" == "sdl3" ]]; then
    echo "SDL3"
  else
    echo "SDL2"
  fi
}

detect_backend_name()
{
  if [[ "${BACKEND,,}" == "sdl3" ]]; then
    echo "sdl3"
  else
    echo "sdl2"
  fi
}

PREMAKE5_ARGS="--file=../../premake5.lua --os=windows --cc=gcc --windows-mingw-build --with-backend=$(detect_backend_arg) $PREMAKE5_ARCH gmake"

if command -v premake5 &> /dev/null
then
    premake5 $PREMAKE5_ARGS || exit 1
elif [ -f ../../premake5 ]; then
    ../../premake5 $PREMAKE5_ARGS || exit 1
else
    echo "premake5 is not available. Please install one."
    exit 1
fi

if [[ "$CONFIG" == *"arm64"* ]]; then
bash ./build_$(detect_backend_name).sh --arch=arm64 || exit 1
else
if command -v x86_64-w64-mingw32-gcc-posix &> /dev/null; then
  export CC=x86_64-w64-mingw32-gcc-posix
  export CXX=x86_64-w64-mingw32-g++-posix
else
  export CC=x86_64-w64-mingw32-gcc
  export CXX=x86_64-w64-mingw32-g++
fi
bash ./build_uiautomation.sh "$ARCH" "$CC" || exit 1
fi

cd ../../make/windows/ || exit

if [ -n "${EEPP_COMPILER_CACHE:-}" ]; then
  # The arm64 toolchain is downloaded above, after CI configures compiler wrappers.
  export CC="$EEPP_COMPILER_CACHE $CC"
  export CXX="$EEPP_COMPILER_CACHE $CXX"
fi

if command -v mingw"$ARCH"-make &> /dev/null
then
  mingw"$ARCH"-make "$@"
else
  # Use x86_64 or arm64 toolchain based on CONFIG
  make "$@"
fi
