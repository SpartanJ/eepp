# Windows eepp SDKs

| Archive variant | Windows compiler | C++ library and CRT |
| --- | --- | --- |
| `mingw` | MinGW-w64 GCC with POSIX threads targeting MSVCRT | libstdc++ and MSVCRT |
| `gcc-ucrt64` | MSYS2 UCRT64 GCC 14.2.0, package revision 3 | libstdc++ and UCRT |
| `llvm-mingw-ucrt` | Upstream llvm-mingw release 20250826 UCRT, Clang 21.1.0 | libc++ and UCRT |
| `msvc` | Visual Studio 2022 MSVC | MSVC STL and UCRT |

The `nightly` GitHub prerelease includes both UCRT MinGW SDK ZIPs after they
pass native Windows validation. The archive follows the existing
`eepp-sdk-windows-x86_64-<variant>-<version>.zip` convention.
The build uses Debian 13 GCC 14.2.0 with MinGW-w64 12.0.0 for GCC
and the matching upstream Linux release for llvm-mingw. The GCC and LLVM
Windows consumers are installed independently.
See the [MSYS2 environment definitions](https://www.msys2.org/docs/environments/)
and the [upstream llvm-mingw release](https://github.com/mstorsjo/llvm-mingw/releases/tag/20250826).

eepp exposes C++ standard-library types in its DLL interface. Use the pinned
consumer family, Windows CRT and C++ library for the archive you select. Build
eepp from source with your compiler if you use another ABI, including MSYS2
CLANG64, or if your application needs a different version of the C++ runtime.
Changing static or dynamic runtime linkage does not bridge the C++ ABIs.

## Link and deploy

For the UCRT MinGW archives, add `include/` and link the import library
`libs/windows/x86_64/eepp.lib` with C++20. For example, in MSYS2 UCRT64, set
`SDK` to the extracted `eepp-sdk` directory and run the following command.

```sh
g++ -std=c++20 -pthread -I"$SDK/include" main.cpp \
  "$SDK/libs/windows/x86_64/eepp.lib" -o my-app.exe
```

With upstream llvm-mingw UCRT, use `x86_64-w64-mingw32-clang++` and omit
`-pthread`. When calling SDL3 directly, also link
`libs/windows/x86_64/libSDL3.dll.a`. The matching SDL3 headers are in
`include/SDL3/`.

Deploy `eepp.dll`, `SDL3.dll`, the eepp module DLLs you use, and the runtime
DLLs listed in `sdk-manifest.json` from the same archive's `bin/` beside your
executable. Keep the runtime notices with your distribution. The packaged
SDL3 binary exposes a C interface and manages its own CRT dependencies.

## Build an isolated UCRT SDK on Linux

Install Premake 4 or 5, GNU Make, Python 3.11 or newer, binutils, curl, xz, zip and
unzip. The Debian GCC bundle also needs the host GMP, ISL, MPC, MPFR, zstd and
zlib libraries. In the eepp checkout, use the following commands for GCC.

```sh
work="$(mktemp -d)"
variant=gcc-ucrt64
bash projects/mingw32/install-sdk-toolchain.sh "$variant" "$work/toolchain"
export PATH="$work/toolchain/usr/bin:$PATH"
export EEPP_SDK_TOOLCHAIN_VERSION=debian-13-gcc-14.2.0-19+27+b1
export EEPP_SDK_RUNTIME_NOTICES="$work/toolchain/notices"
bash projects/mingw32/make.sh --toolchain="$variant" --build-dir="$work/build" \
  --backend=sdl3 config=release_x86_64 -j"$(nproc)"
bash projects/scripts/package_sdk.sh windows x86_64 --toolchain "$variant" \
  --build-dir "$work/build" --strip
```

For LLVM, select `llvm-mingw-ucrt`, put `$work/toolchain/bin` on `PATH`, and
set `EEPP_SDK_TOOLCHAIN_VERSION=llvm-mingw-20250826-ucrt`. Use a separate
build directory for each variant and generator. Pass `--premake=4` to
`make.sh` for Premake 4. It accepts the same `config=release_x86_64` argument
and produces the same SDK ZIP layout. The ZIP is placed in the build directory's
`sdk/` by default. `--output-dir` selects another archive directory and
`--stage-dir` selects where to create the temporary packaging tree.

The build accepts absolute paths or executable names in `CC`, `CXX`, `AR`,
`RANLIB`, `WINDRES`, `DLLTOOL`, `AS` (GCC), `STRIP` and `OBJDUMP`. For
a custom toolchain, supply its runtime notices and set its version label
before building. For the legacy default, invoke the existing make and package
commands without a toolchain selector.

## Validate an exact Windows ZIP

On native Windows, install the consumer listed above. From the eepp checkout,
run the verifier with the ZIP path and the compiler's own objdump. The GCC
example uses PowerShell and an MSYS2 installation under `C:\msys64`.

```powershell
python projects/scripts/windows-sdk.py verify path/to/eepp-sdk-windows-x86_64-gcc-ucrt64-nightly.zip `
  --variant gcc-ucrt64 --compiler C:\msys64\ucrt64\bin\g++.exe `
  --objdump C:\msys64\ucrt64\bin\objdump.exe --compiler-version 14.2.0
```

For LLVM, use `--variant llvm-mingw-ucrt`, the upstream
`x86_64-w64-mingw32-clang++.exe` and `llvm-objdump.exe`, and compiler version
`21.1.0`. The verifier extracts into a temporary directory, audits imports and
architecture, and links using only SDK headers and libraries. The probe checks
`Clock`, passes and destroys long strings and a vector across the eepp DLL
boundary, creates a hidden SDL3 window and loads the VFS module. It runs with
the archive's DLLs and the Windows system directory on the loader path.
The CI artifacts include the ZIP inventory and SHA-256 for the tested archive.
