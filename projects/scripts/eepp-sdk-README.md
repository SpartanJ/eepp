# eepp SDK

Self-contained snapshot of the [eepp](https://github.com/SpartanJ/eepp) framework:
runnable demos and tools, the assets they need, and the compiled libraries ready to be
linked against by your own applications.

Version: @SDK_VERSION@ ("nightly" is a rolling build of the latest development
changes; eepp-%d.%d.%d versions are stable releases)

## Package layout

```
bin/                    Tools and examples/demos (release builds)
bin/assets/             Assets required by the shipped binaries
bin/                    Runtime libraries co-located with the binaries
libs/<platform>/<arch>/ Libraries for linking against eepp
include/                Public C++ headers
docs/articles/          Framework documentation articles
Applications/           Standalone app bundles (macOS only)
```

Use `#include <amalgamate/eepp.hpp>` as an alternative to `#include <eepp/ee.hpp>`.
The SDK generates it from the same checkout as its libraries. It is not header-only:
link the SDK libraries as usual, and include optional module headers separately.

## Running the demos and tools

Every binary in `bin/` is ready to run:

- **Windows:** double-click any `.exe`.
- **Linux and FreeBSD:** run any binary from a file manager or a terminal, for example
  `bin/ecode`. The binaries locate the shared libraries relative to their own
  location (`$ORIGIN` rpath), so the package can live anywhere on disk.
- **Haiku:** run the binaries from Tracker or a terminal. The package includes the
  matching shared libraries beside the applications in `bin/`.
- **macOS:** the shipped binaries and libraries are ad-hoc signed and resolve
  their dependencies through `@loader_path`, so they can be launched straight
  from Finder or a terminal. The macOS SDK also includes app bundles in
  `Applications/`; individual DMGs are published alongside the SDK archive.

The SDK uses the SDL3 backend and bundles its runtime library in `bin/`
(`SDL3.dll`, `libSDL3.so.0`, or `libSDL3.0.dylib`). Applications linked against
this SDK need SDL3; SDL2 is not a compatible replacement. When deploying your
own application, ship the matching SDL3 runtime alongside eepp or install SDL3
through the target system's package manager.

## Linking against eepp

Add `include/` to your include path and link against the libraries in
`libs/<platform>/<arch>/`. Use C++20 and the toolchain matching the SDK package:

- Dynamic linking: link against the shared library (`eepp.dll` / `libeepp.so` /
  `libeepp.dylib` and the matching import library when applicable).
- The SDK also ships `eepp-eterm`, `eepp-maps`, `eepp-physics`, and `eepp-vfs` as shared
  libraries with their public headers and Windows import libraries. Link the modules you use
  alongside the shared eepp core. Full desktop builds produce all four modules.
- Static Maps, Physics, eterm, and language syntax highlighting libraries are also included.
  Define `EE_ETERM_STATIC` when linking the `eterm` static library.
- Global Shortcuts provides `eepp-globalshortcuts` for shared linking and
  `eepp-globalshortcuts-static` for static linking. Use `<eepp/globalshortcuts.hpp>` for either
  variant. The API is in `EE::System::GlobalShortcuts`. Define `EE_GLOBALSHORTCUTS_STATIC`
  in a static consumer and link the native backend libraries used by that archive.
  For the Wayland portal backend, also link `eepp-dbus-static` on Linux and FreeBSD
  and `dl` on Linux. The shared module uses the eepp shared library.
- System Tray provides `eepp-systray` for shared linking and `eepp-systray-static` for static
  linking. Use `<eepp/systray.hpp>` for either variant. The API is in
  `EE::System::SystemTray`; see `docs/articles/system_tray.md`. Define `EE_SYSTRAY_STATIC` in a
  static consumer and link the backend libraries used by that archive: `eepp-dbus-static` and
  `dl` (Linux) for StatusNotifierItem and `xcb` for XEmbed on Linux and FreeBSD, `shell32`,
  `user32` and `gdi32` on Windows, `AppKit` on macOS.

For MSVC applications, include `<SDL3/SDL_main.h>` in exactly one source file and link
`SDL3.lib` alongside eepp, using the matching SDL3 development headers and import library.
SDL3 supplies the console/GUI startup wrappers through that header; there is no `SDL3main.lib`.
The repository's Premake 4 and Premake 5 projects add this startup code automatically.

On Windows, choose the SDK that matches your compiler and C++ runtime. The legacy
`mingw` archive uses GCC, libstdc++ and MSVCRT. The `gcc-ucrt64` archive targets
MSYS2 UCRT64 GCC with libstdc++. The `llvm-mingw-ucrt` archive targets upstream
llvm-mingw with libc++. The `msvc` archive uses the Visual Studio toolchain.

The UCRT archives include `sdk-manifest.json` and list the runtime DLLs shipped
in `bin/`. Deploy the eepp DLLs you use, `SDL3.dll`, and the listed runtime DLLs
beside your application's executable. See the compiler versions, link command
and native Windows validation steps in [Windows SDKs](docs/articles/windows_sdk.md).

Start with the documentation in `docs/articles/` and the sources of the shipped
examples (available in the repository under `src/examples/`) to learn the API.

## Native file dragging

`include/eepp/window/draganddrop.hpp` provides outbound local-file dragging. Query
`DragAndDrop::getCapabilities()` before enabling an external drag gesture. Windows, macOS, X11 and
Wayland sources are supported with SDL2 and SDL3. X11 and Wayland support requires their development
headers when building eepp; their client libraries load dynamically at runtime. An unavailable
backend returns `Unsupported`. The existing SDL file and text drop callbacks continue to work.

Started drags show a bitmap preview and action feedback. Supply an RGB/RGBA widget snapshot
through `DragOffer::preview`, or use the generated file/count icon. Snapshot pixels are copied during
`startDrag()`; the session never retains a widget or the supplied Image.

Unix consumers do not need to link `X11` or `wayland-client`. Static Windows builds need `shell32`
alongside eepp's OLE dependencies (`ole32`, `uuid`); the Premake scripts include them automatically.
See `docs/articles/native_drag_and_drop.md` for usage examples, source lifetime rules and supported
behavior.

See `docs/articles/application_packaging.md` for standalone application packaging and asset manifests.

## Building an SDK snapshot

The desktop application packagers default to SDL3. Select SDL3 explicitly when
building SDK artifacts directly with Premake. CI builds use the upstream release
pinned in `premake5.lua`. Clean the affected build configuration when switching
backends because object directories are shared.

```sh
# Linux: install the pinned SDL3 release, then build release binaries.
bash projects/linux/scripts/install_sdl3.sh
premake5 --disable-static-build --with-backend=SDL3 gmake
make -C make/linux -j$(nproc) config=release_x86_64
bash projects/scripts/package_sdk.sh linux x86_64 --strip

# Windows SDK through MinGW on Linux.
bash projects/mingw32/make.sh --backend=sdl3 config=release_x86_64 -j$(nproc)
bash projects/scripts/package_sdk.sh windows x86_64 --strip

# macOS: build and use the pinned SDL3 dylib.
brew install cmake pkg-config premake
sdl_prefix="$(mktemp -d)"
bash projects/scripts/build-sdl3.sh "$sdl_prefix/build" --install \
  -DCMAKE_INSTALL_PREFIX="$sdl_prefix" -DCMAKE_INSTALL_LIBDIR=lib
export PKG_CONFIG_PATH="$sdl_prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
bash projects/macos/make_no_fw.sh --backend=SDL3 config=release_arm64
bash projects/scripts/package_sdk.sh macos arm64

# FreeBSD: native x86_64 build (libraries are stored under libs/bsd/).
pkg install -y bash git curl premake5 gmake cmake pkgconf dbus libxkbcommon libxcb \
  libglvnd mesa-libs libXcursor libXext libXfixes libXi libXrandr libXScrnSaver libXtst \
  wayland wayland-protocols libepoll-shim libudev-devd libinotify
bash projects/scripts/build-sdl3.sh "$(mktemp -d)" --install -DCMAKE_INSTALL_PREFIX=/usr/local
premake5 --disable-static-build --with-backend=SDL3 gmake
gmake -C make/bsd -j$(sysctl -n hw.ncpu) config=release_x86_64 all
bash projects/scripts/package_sdk.sh freebsd x86_64 --strip

# Haiku: native x86_64 build.
pkgman install -y cmake curl unzip pkgconfig mesa_devel git gcc premake5
sdl_prefix="$HOME/config/non-packaged"
bash projects/scripts/build-sdl3.sh "$(mktemp -d)" --install \
  -DCMAKE_INSTALL_PREFIX="$sdl_prefix" -DCMAKE_INSTALL_LIBDIR=lib
export PKG_CONFIG_PATH="$sdl_prefix/lib/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
premake5 --disable-static-build --with-backend=SDL3 gmake
make -C make/haiku -j$(nproc) config=release_x86_64 all
bash projects/scripts/package_sdk.sh haiku x86_64 --strip
```

For MSVC, generate with `premake5.exe --windows-vc-build --disable-static-build
--with-backend=SDL3 vs2022`, build the release solution, then run
`projects\scripts\package_sdk.ps1 -Platform msvc`. SDK CI workflows select SDL3
and the packagers require its runtime library.

## Notes

- These are unstable nightly builds; APIs may change at any time.
- Report issues at https://github.com/SpartanJ/eepp/issues
