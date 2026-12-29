# Packaging applications

Each platform has one application packager. Pass the Premake target name as the first argument:

```sh
projects/linux/build.app.sh eterm
projects/linux/build.app.sh eemix
projects/macos/build.app.sh eeiv --dmg
projects/mingw32/build.app.sh eproc --arch x86_64
projects/freebsd/build.app.sh eefm
projects/haiku/build.app.sh ecode
```

On Windows with MSVC:

```powershell
projects/windows/build.app.ps1 -App eterm -Arch x64
```

The registered applications are `ecode`, `eterm`, `eeiv`, `eproc`, `eefm`, `eemix`, and `eeclip`.
eemix is only packaged for Linux and FreeBSD, the platforms with an audio backend.
Outputs go to `projects/<platform>/<app>/`. Linux produces an AppImage and a tar.gz, FreeBSD and Haiku produce
a tar.gz, Windows produces a zip, and macOS produces an app bundle with an optional DMG. The
MinGW platform directory is `mingw32`, while its archives use the name `windows`.
The existing `projects/<platform>/ecode/` entry points forward to these packagers.
Application packages default to SDL3. The ecode and SDK workflows use the upstream SDL3
release pinned in `premake5.lua`. The SDK README includes the platform build steps.

On Haiku, applications with a tray icon load `libeepp-systray-deskbar.so` from the directory of their
executable. The packager adds it for the executables that refer to it.

On Linux and FreeBSD, eemix loads the system's `libpulse.so.0` at runtime and needs a running
PulseAudio server or PipeWire's PulseAudio service. See the [eemix README](../../src/tools/eemix/README.md)
for runtime package names.

Linux cross builds require `CC` and `CXX` to select the target toolchain, along with its
`STRIP` tool. The packager locates SDL using the target compiler's library search paths;
install the target SDL3 runtime with `bash projects/linux/scripts/install_sdl3.sh --aarch64`
when cross-compiling for ARM64. This also applies to `--skip-build`.

### Additional AnyLinux images

On native Linux x86_64 or arm64, add `--anylinux` to generate a separate AnyLinux image
alongside the conventional AppImage and tarball:

```sh
projects/linux/build.app.sh ecode --anylinux
# ecode-linux-<version>-<arch>.AppImage
# ecode-anylinux-<version>-<arch>.AppImage
# ecode-linux-<version>-<arch>.tar.gz
```

Install `curl`, `patchelf`, `binutils`, `xvfb` and `xauth` in the build environment, as well
as the application's SDL runtime, Mesa OpenGL drivers and the build host's `libcrypt.so.1`
and `libfontconfig.so.1` and `libdbus-1.so.3` (`libcrypt1`, `libfontconfig1` and
`libdbus-1-3` on Ubuntu). Compatible copies
are bundled to avoid loading Alpine's musl libraries into the glibc process. Fontconfig
remains optional for eepp; the AnyLinux package includes it for system-font support.
When packaging on glibc, use
glibc 2.33 or newer (for example Ubuntu 22.04): sharun requires the loader's `--argv0`
option. This requirement applies to the build environment, not to the user's system.
The packager downloads a pinned,
checksum-verified [quick-sharun](https://github.com/pkgforge-dev/Anylinux-AppImages)
script, which downloads its versioned packaging tools and checks their checksums. `QUICK_SHARUN`
can point to a local script for development instead of using the pinned download.

AnyLinux bundles libc, its loader and graphics dependencies and uses sharun with the DwarFS
uruntime. This broadens compatibility to musl and non-FHS systems and provides automatic
fallback when FUSE is unavailable. Bundled Mesa can substantially increase download size;
the conventional downloads remain available. The package deliberately retains LLVM-backed
llvmpipe for software rendering when GPU access or drivers are unavailable, using
quick-sharun's `I_WANT_FAT_APPIMAGE=1` override. Runtime compatibility still needs verification
on the target distributions and GPUs; bundling userspace libraries does not remove kernel
or driver requirements. See the [upstream guide](https://pkgforge-dev.github.io/Anylinux-AppImages/HOW-TO-MAKE-THESE.html).

Deployment uses a temporary AppDir and leaves the conventional package's binaries and
launcher untouched. It preserves the SDL runtime supplied by the conventional build rather
than substituting the packaging host's SDL version. This applies to both SDL2 and SDL3;
changing the conventional build's backend or SDL version needs no separate AnyLinux setting.
SDL's audio, device and window-decoration
dependencies are collected separately. Assets remain accessible next to both sharun executable
locations, including when the image is extracted. AnyLinux images contain stripped binaries; the
existing `--with-debug-symbols` archive remains the source of debug symbols.

Dependency collection runs the application under Xvfb, so cross-packaging is rejected.
The ecode x86_64 nightly stages its conventional tarball as an artifact. A separate optional
Ubuntu 22.04 job repackages those exact binaries with newer runtime libraries and checks
`--version` before uploading the AnyLinux image to the same release. Failure of this job does
not block the conventional downloads. The ARM64 nightly continues to use the
conventional format because it is cross-compiled on x86_64. Native arm64 builds can opt in
with the same flag.

The Alpine regression environment includes gcompat and host Fontconfig. The workflow also
checks hidden native-window and UI startup under Xvfb, both with bundled Fontconfig and with
Fontconfig loading blocked to exercise eepp's optional-dependency fallback.

Runtime-loaded libraries need explicit deployment roots because startup tracing may never
exercise their feature. Fontconfig, D-Bus and libcrypt are always included. quick-sharun
collects their linked dependencies recursively, including Fontconfig's FreeType, PNG,
compression and Brotli libraries; these must come from the same build environment.
Available SDL device and audio clients are passed explicitly as well, including ALSA,
PipeWire, sndio and JACK. Existing OpenGL, X11/Wayland and PulseAudio deployment handles
their associated libraries and data. D-Bus's client library connects to the host's session
and system buses; the package does not start a separate D-Bus daemon.

For `eefm`, the packager also requires `libturbojpeg.so.0` and `libarchive.so.13`
(`libturbojpeg0` and `libarchive13` on Ubuntu) for JPEG thumbnails and archive browsing.
These libraries are not required by ecode's current runtime paths.

### AppImage updates

Set `UPINFO` to embed an AppImageUpdate update source when packaging. For example:

```sh
UPINFO='gh-releases-zsync|SpartanJ|eepp|nightly|ecode-linux-*-x86_64.AppImage.zsync' \
    projects/linux/build.app.sh ecode --version nightly
```

Conventional images need `zsyncmake` (Ubuntu's `zsync` package) to generate the accompanying
`.AppImage.zsync` file. AnyLinux's tool includes its generator. Publish the image and its
matching `.zsync` together; both packagers require metadata when `UPINFO` is specified.
Use a separate `ecode-anylinux-*` pattern when invoking `package-anylinux.sh` directly.
The nightly and tagged-release workflows configure their own repository, channel, format
and architecture patterns and upload both files. Tagged releases use `latest-all`, supported
by [pkgforge-dev/AppImageUpdate](https://github.com/pkgforge-dev/AppImageUpdate), because
the release workflow currently marks its releases as prereleases.

### Checking AnyLinux fallback

The AnyLinux file is named `ecode-anylinux-<version>-<arch>.AppImage`; conventional images
use `ecode-linux-<version>-<arch>.AppImage`. Check `--appimage-version` to identify the runtime.
AnyLinux uses uruntime and can fall back without FUSE. When namespaces are also unavailable,
it can extract and run; `--appimage-extract-and-run` explicitly selects that mode.

## Assets

An application's `src/tools/<app>/assets.list` declares its packaged files, one path per line,
relative to the source `bin/` directory. Directories include their entire contents. Blank lines
and lines starting with `#` are ignored. Shared manifests are included with `@include`; include
paths are relative to the manifest containing the directive:

```text
@include ../../../projects/scripts/app-assets.list
assets/icon/myapp.png
assets/colorschemes/terminalcolorschemes.conf
```

`projects/scripts/app-assets.list` contains the base fonts, icon fonts and Breeze theme. Add
application-specific resources to the application's manifest rather than to platform scripts.

An optional `assets.<platform>.list` adds platform-specific files after the common list.
Platform names are `linux`, `macos`, `windows`, `freebsd` and `haiku`. A line can map a source to
a different destination using `source|destination`; both paths are relative to the source bin
or package resource directory respectively. For example, macOS can export an icon under the
application's bundle name:

```text
assets/icon/myapp.icns|myapp.icns
```

Use the same manifests independently of packaging:

```sh
projects/scripts/copy_app_assets.sh eterm ./bin /tmp/eterm-resources macos
```

```powershell
projects/scripts/copy_app_assets.ps1 -App eterm -SourceDir ./bin -DestDir ./eterm -Platform windows
```

These helpers merge files into the destination; the build packagers create a fresh staging
directory on every run. Missing declared assets fail packaging.

## Versions and new applications

Every distributable application has `src/tools/<app>/version.hpp`. Define three decimal integer
macros with the uppercase application name as the prefix (`-` becomes `_`):

```cpp
#define MYAPP_MAJOR_VERSION 0
#define MYAPP_MINOR_VERSION 1
#define MYAPP_PATCH_LEVEL 0
```

These fields match ecode's existing convention. Applications may add their own version API and
other metadata to the header. Packaging reads only these three macros. The new tool headers
start at `0.1.0`; ecode retains its existing version.

The default archive label is `major.minor.patch`. `--version nightly` (or PowerShell
`-Version nightly`) overrides artifact names; macOS bundle version fields remain numeric and
come from the header. This lets SDK release labels differ from individual tool versions.

### Adding an application

1. Add the executable target to `premake5.lua` and `premake4.lua`, following a neighboring tool.
   Use the same lowercase identifier for the target and `src/tools/<app>/`, for example `myapp`.
   Ensure the target is included in the platform's release build before selecting it for CI
   verification.
2. Add `src/tools/myapp/version.hpp` with the three integer macros shown above, and an
   `assets.list` containing the shared manifest and every application-specific resource:

   ```text
   @include ../../../projects/scripts/app-assets.list
   assets/icon/myapp.png
   ```

   Add platform overlays for resources that differ by OS. For example, `assets.macos.list`
   can contain `assets/icon/myapp-macos.png` and `assets/icon/myapp.icns`.
3. Add the SVG icon under `bin/assets/icon/` and register it in `APPS` in
   `projects/scripts/generate_app_icons.py`, following an existing application. Generate its
   PNG and platform icons with `--app myapp`; use `--macos-only` when generating just the macOS
   variants. Include the generated runtime icons in the manifests and use
   `Sys::getResourcePath( "myapp" )` when locating the application's resources.
4. Package the release build with the generic platform entry point and verify its output using
   the checks below. New applications use these existing entry points; no application-specific
   packaging wrapper is needed.

The SDK packagers discover tools through `src/tools/*/assets.list`. Adding a manifest registers
the tool for SDK packaging; the executable must also have been built for that platform.

A tool that only works on some platforms lists them in `src/tools/<app>/platforms.list`, one per
line: `linux`, `freebsd`, `haiku`, `macos` or `windows`. The SDKs of other platforms leave it out,
and their application packagers reject it. Without the file, a tool is packaged for all of them.

## macOS bundles and DMGs

```sh
projects/macos/build.app.sh eterm --dmg
projects/macos/build.app.sh ecode
# Sign/notarize the app before creating the release DMG when using Developer ID signing.
projects/macos/create.dmg.sh ecode --version nightly
```

The macOS packager uses `make_no_fw.sh` for dylib builds and `make.sh` for framework builds.
Use `--use-frameworks` to link against the selected SDL framework in `/Library/Frameworks`.
Cross builds use Premake 5 and require libraries built for the requested architecture. The
Intel ecode cross-build entry point selects `x86_64`.

Assets live in `Contents/Resources/assets`. `Sys::getResourcePath()` resolves the resource base
for macOS bundles and Linux/BSD AppImages, and returns the executable directory for ordinary
builds. Pass the application name, such as `Sys::getResourcePath( "eterm" )`, to also resolve
Emscripten's `<app>/assets` preload layout when present, with shared `assets/` as the fallback.
Web resource paths are absolute, so they remain valid when the application changes its working
directory.
`UIApplication` uses the unnamed resource base by default; set `Settings::basePath` to the named
resource base for app-specific Web preloads. Applications can append `assets/` to this base to
locate their assets. A symlink in `Contents/MacOS` also supports applications using
executable-relative assets. Runtime libraries are discovered from Mach-O dependencies, copied
into `Contents/MacOS`, relocated and ad-hoc signed along with the bundle. System libraries remain
provided by macOS. An app-specific `Info.plist.tpl` is used when present, preserving ecode's
document associations; other applications receive a standard plist
and their manifest's ICNS icon. Templates can use `APP_NAME`, `APP_VERSION_STRING`,
`APP_MAJOR_VERSION`, `APP_MINOR_VERSION` and `APP_PATCH_LEVEL` placeholders. Generate application
icons from their SVG sources with `projects/scripts/generate_app_icons.py --app <app> --macos-only`.

If Finder or the Dock still shows an older icon, quit the application and run:

```sh
projects/scripts/reset-macos-icon-cache
```

The script moves the current user's persistent Dock and IconServices caches into a temporary
backup directory, prints its location, and restarts IconServices, Finder and the Dock. Reopen
the application afterward to load the regenerated runtime icon.

DMG creation uses macOS's built-in `hdiutil` and includes the app and an Applications shortcut.
`--dmg` creates it immediately; the separate `create.dmg.sh` supports the existing release
signing/notarization sequence.

To build and create DMGs for several applications in sequence, pass their names before any
shared packaging options. `all` selects ecode, eefm, eeiv, eproc and eeclip:

```sh
projects/macos/build.and.create.dmg.sh eproc ecode eeiv
projects/macos/build.and.create.dmg.sh all
```

For an existing build, skip compilation and optionally select a staged source/output directory:

```sh
projects/macos/build.app.sh eproc --skip-build --dmg --arch arm64 \
  --source-dir /path/to/sdk/bin --output-dir /tmp/packages --version nightly
```

The source directory must contain the executable, declared assets and its runtime libraries,
or the dependencies must be resolvable from their original build locations. Premake's minimal
`bin/<app>.app` executable layout is also supported. `--skip-build`, `--source-dir` and
`--output-dir` are available on all shell packagers; MSVC uses `-SkipBuild`, `-SourceDir` and
`-OutputDir`.

## SDK packages

`projects/scripts/package_sdk.sh macos <arch>` creates standalone DMGs next to the SDK archive
and includes the app bundles in the SDK's `Applications/` directory. It reuses the relocated
SDK binaries and SDL3 runtime without rebuilding them. CI uploads and publishes the DMGs with
the SDK archive. Other SDK platforms continue to include the registered tools as executables.

## Verifying a new application

Run the packaging regression suite from the repository root:

```sh
python3 projects/scripts/tests/test_app_packaging.py
```

The suite uses temporary directories and skips compilation. Unix hosts check the shell
packagers. Windows checks the PowerShell packager's manifest includes, platform overlays, DLL
selection, version labels, symbol archives and removal of stale package contents, and skips
the Unix-only checks. Set `EEPP_TEST_POWERSHELL` to explicitly enable the PowerShell checks on
another host. The generic fixture tests cover new tools that follow the same conventions
without adding a test for each tool.

After an x64 MSVC/SDL3 release build, check an application's actual Windows executable and assets:

```powershell
$env:EEPP_TEST_WINDOWS_APPS = 'myapp'
python projects/scripts/tests/test_app_packaging.py PowerShellPackaging
```

This invokes `projects/windows/build.app.ps1 -SkipBuild`, verifies ZIP integrity, compares the
packaged executable and runtime DLLs with the build outputs, and checks the app icon, Breeze
theme and base font. It expects `bin/myapp.exe`, `bin/SDL3.dll`, the declared assets, and
`eepp.dll` in either `bin/` or `libs/windows/x86_64/`. The required app icon follows the
`assets/icon/myapp.png` naming convention. Packaging declares all other app resources through
the manifests; exercise features that load those resources when checking the packaged app.

`EEPP_TEST_WINDOWS_APPS` accepts a comma-separated list. To add a built tool to the Windows CI
check, append its identifier to this variable in the **Application packaging tests** step of
`.github/workflows/eepp-windows-build-check.yml`, for example `eproc,myapp`. The step reuses the
existing build, and reports failures per application. It currently selects `eproc`
and `eeclip`.

Optional environment variables select other inputs:

| Variable | Purpose |
| --- | --- |
| `EEPP_TEST_WINDOWS_BIN` | Source directory containing Windows binaries and assets; defaults to the repository's `bin/`. |
| `EEPP_TEST_POWERSHELL` | PowerShell executable; also enables these checks on Unix hosts. On Windows the suite otherwise searches for `pwsh`, then `powershell`. |
| `EEPP_TEST_RESOURCE_BINARY` | Native unit-test executable used to check staged macOS bundle and Linux/BSD AppImage resource paths. |
| `EEPP_TEST_SDL3_DYLIB` | SDL3 dylib used by the macOS SDK/app/DMG integration fixture. |

Linux and macOS CI run the generic suite and native resource-path checks. macOS also enables
the SDK/DMG fixture. To inspect a new tool's real macOS or Linux package, use its platform
packager with `--skip-build` after compiling it, then launch the packaged copy. Keep the launch
working directory outside the checkout to verify that the package supplies its own resources.
