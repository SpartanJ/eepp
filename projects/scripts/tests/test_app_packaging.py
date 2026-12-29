#!/usr/bin/env python3
"""Packaging integration checks using isolated inputs; no project build is required."""

import os
from pathlib import Path
import platform
import plistlib
import shutil
import subprocess
import tarfile
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[3]
POWERSHELL = os.environ.get("EEPP_TEST_POWERSHELL") or shutil.which("pwsh") or shutil.which("powershell")


class PackagingFixture(unittest.TestCase):
    def prepare_sdk_headers(self):
        headers = self.root / "include/eepp"
        headers.mkdir(parents=True)
        (headers / "ee.hpp").write_text("#include <eepp/sdk-fixture.hpp>\n")
        (headers / "sdk-fixture.hpp").write_text("struct SDKHeaderFixture {};\n")

    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory(prefix="eepp packaging ")
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name).resolve()
        shutil.copytree(ROOT / "projects/scripts", self.root / "projects/scripts")
        for target in ("linux", "freebsd", "haiku", "macos", "mingw32"):
            destination = self.root / "projects" / target
            destination.mkdir(parents=True)
            shutil.copy2(ROOT / "projects" / target / "build.app.sh", destination)
        shutil.copy2(ROOT / "projects/macos/create.dmg.sh", self.root / "projects/macos")
        shutil.copy2(ROOT / "projects/macos/build.and.create.dmg.sh", self.root / "projects/macos")
        (self.root / "projects/windows").mkdir()
        shutil.copy2(ROOT / "projects/windows/build.app.ps1", self.root / "projects/windows")
        self.app = self.root / "src/tools/sample"
        self.app.mkdir(parents=True)
        (self.app / "version.hpp").write_text(
            "#define SAMPLE_MAJOR_VERSION 1\n#define SAMPLE_MINOR_VERSION 2\n"
            "#define SAMPLE_PATCH_LEVEL 3\n"
        )
        (self.app / "assets.list").write_text(
            "# Shared resources\n@include shared.list\nassets/icon/sample.png\n"
        )
        (self.app / "shared.list").write_text("assets/ui\n")
        (self.app / "assets.macos.list").write_text(
            "assets/icon/shared.icns|assets/icon/sample.icns\n"
        )
        (self.app / "assets.windows.list").write_text("assets/ui/theme.css|platform/windows.css\n")
        self.source = self.root / "bin"
        for asset in ("ui/theme.css", "icon/sample.png", "icon/shared.icns"):
            path = self.source / "assets" / asset
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(asset)
        for module in ("eterm", "maps", "physics", "vfs", "globalshortcuts", "systray"):
            headers = Path("src/modules") / module / "include"
            shutil.copytree(ROOT / headers, self.root / headers)
        self.output = self.root / "output"
        self.env = dict(os.environ)


@unittest.skipIf(os.name == "nt", "Unix packagers are checked on Linux and macOS")
class AppPackaging(PackagingFixture):
    def setUp(self):
        super().setUp()
        self.commands = self.root / "commands"
        self.commands.mkdir()
        self.env = dict(os.environ, PATH=str(self.commands) + os.pathsep + os.environ["PATH"])
        self.command("strip", "exit 0")
        self.command("nproc", "echo 2")
        self.command("getconf", 'if [ "$1" = GNU_LIBC_VERSION ]; then echo "glibc 2.35"; else /usr/bin/getconf "$@"; fi')
        self.command("appimagetool", '''
update_info=
if [ "$1" = -u ]; then update_info=$2; shift 2; fi
[ -f "$1/sample.desktop" ] && touch "$2"
[ -z "$update_info" ] || printf '%s\\n' "$update_info" > "$2.zsync"
''')
        # ldd's paths are whitespace-delimited; use an external no-space runtime fixture.
        self.runtime = tempfile.TemporaryDirectory(prefix="eepp-sdl-")
        self.addCleanup(self.runtime.cleanup)
        runtime = Path(self.runtime.name) / "libSDL3.so.0"
        runtime.write_text("SDL3 runtime")
        self.crypt = Path(self.runtime.name) / "libcrypt.so.1"
        self.crypt.write_text("glibc libcrypt")
        self.fontconfig = Path(self.runtime.name) / "libfontconfig.so.1"
        self.fontconfig.write_text("glibc fontconfig")
        self.dbus = Path(self.runtime.name) / "libdbus-1.so.3"
        self.dbus.write_text("glibc dbus")
        self.command("ldconfig", f'echo "libcrypt.so.1 (libc6,x86-64) => {self.crypt}"\n'
                     f'echo "libfontconfig.so.1 (libc6,x86-64) => {self.fontconfig}"\n'
                     f'echo "libdbus-1.so.3 (libc6,x86-64) => {self.dbus}"')
        self.command("ldd", f'echo "libSDL3.so.0 => {runtime} (0x1)"')
        (self.source / "libeepp.so").write_text("eepp runtime")
        (self.source / "sample").write_text('#!/bin/sh\nprintf "%s\\n" "$@"\n')
        (self.source / "sample").chmod(0o755)

    def command(self, name, body):
        path = self.commands / name
        path.write_text("#!/bin/sh\nset -e\n" + body + "\n")
        path.chmod(0o755)

    def run_script(self, script, *args, check=True):
        result = subprocess.run(
            ["bash", str(self.root / "projects" / script), *map(str, args)],
            env=self.env, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            cwd=self.root,
        )
        if check:
            self.assertEqual(result.returncode, 0, result.stdout)
        return result

    def package(self, target, *args, check=True):
        return self.run_script(
            f"{target}/build.app.sh", "sample", "--skip-build", "--arch", "x86_64",
            "--source-dir", self.source, "--output-dir", self.output, *args, check=check,
        )

    def test_manifest_includes_and_platform_mapping(self):
        self.run_script("scripts/copy_app_assets.sh", "sample", self.source, self.output, "macos")
        self.assertEqual((self.output / "assets/ui/theme.css").read_text(), "ui/theme.css")
        self.assertEqual((self.output / "assets/icon/sample.icns").read_text(), "icon/shared.icns")
        # Repeated directory copies merge without introducing ui/ui nesting.
        self.run_script("scripts/copy_app_assets.sh", "sample", self.source, self.output, "macos")
        self.assertFalse((self.output / "assets/ui/ui").exists())

    def test_common_assets_exclude_other_platforms(self):
        self.run_script("scripts/copy_app_assets.sh", "sample", self.source, self.output, "linux")
        self.assertFalse((self.output / "assets/icon/sample.icns").exists())

    def test_missing_asset_fails(self):
        (self.source / "assets/ui").rename(self.source / "assets/renamed")
        result = self.run_script("scripts/copy_app_assets.sh", "sample", self.source, self.output, check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Missing asset", result.stdout)

    def test_non_ascii_asset_name_fails(self):
        (self.source / "assets/ui/Ros\u00e9 Pine.css").write_text("")
        result = self.run_script("scripts/copy_app_assets.sh", "sample", self.source, self.output, check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Asset file names must be ASCII", result.stdout)
        self.assertIn("Pine.css", result.stdout)

    def test_linux_archives_and_launcher(self):
        self.command("uname", "echo x86_64")
        self.package("linux", "--backend", "SDL3", "--version", "nightly")
        self.assertTrue((self.output / "sample-linux-nightly-x86_64.AppImage").is_file())
        archive = self.output / "sample-linux-nightly-x86_64.tar.gz"
        with tarfile.open(archive) as package:
            names = package.getnames()
            self.assertIn("sample/libs/libeepp.so", names)
            self.assertIn("sample/libs/libSDL3.so.0", names)
            self.assertNotIn("sample/AppRun", names)
            for name in ("sample/sample", "sample/sample.bin"):
                destination = self.output / "extracted" / name
                destination.parent.mkdir(parents=True, exist_ok=True)
                destination.write_bytes(package.extractfile(name).read())
                destination.chmod(0o755)
        result = subprocess.run(
            [str(self.output / "extracted/sample/sample"), "argument with spaces", "-f"],
            text=True, capture_output=True, check=True,
        )
        self.assertEqual(result.stdout.splitlines(), ["argument with spaces", "-f"])

    def test_linux_cross_runtime_uses_target_compiler(self):
        self.command("uname", "echo x86_64")
        marker = self.root / "host-ldd-called"
        self.command("ldd", f'touch "{marker}"; echo "not a dynamic executable" >&2; exit 1')
        compiler = self.commands / "aarch64-linux-gnu-g++"
        self.env["CXX"] = str(compiler)
        runtime = self.root / "target libraries"
        runtime.mkdir()
        self.command(compiler.name, f'printf "%s/%s\\n" "{runtime}" "${{1#-print-file-name=}}"')
        for backend, library in (("SDL2", "libSDL2-2.0.so.0"), ("SDL3", "libSDL3.so.0")):
            with self.subTest(backend=backend):
                (runtime / library).write_text(f"ARM64 {backend}")
                self.package("linux", "--arch", "aarch64", "--backend", backend)
                with tarfile.open(self.output / "sample-linux-1.2.3-arm64.tar.gz") as package:
                    self.assertEqual(package.extractfile(f"sample/libs/{library}").read(),
                                     f"ARM64 {backend}".encode())
                self.assertFalse(marker.exists(), "Cross packaging must not execute host ldd")
        self.env.pop("CXX")
        self.env["CC"] = str(compiler)
        self.package("linux", "--arch", "aarch64", "--backend", "SDL3")
        self.env.pop("CC")
        result = self.package("linux", "--arch", "aarch64", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Cross packaging requires CXX or CC", result.stdout)
        # GCC returns the input name when the target library cannot be found.
        self.env["CXX"] = str(compiler)
        self.command(compiler.name, 'echo "${1#-print-file-name=}"')
        result = self.package("linux", "--arch", "aarch64", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Cannot resolve libSDL3.so.0", result.stdout)

    def test_linux_cross_build_uses_target_pkg_config(self):
        self.command("uname", "echo x86_64")
        runtime = Path(self.runtime.name) / "libSDL3.so.0"
        runtime.write_text("ARM64 SDL3 runtime")
        self.command("aarch64-linux-gnu-g++", f'''
case "$1" in
    -print-multiarch) echo aarch64-linux-gnu ;;
    -print-file-name=libSDL3.so.0) echo "{runtime}" ;;
    *) exit 1 ;;
esac
''')
        self.env["CXX"] = str(self.commands / "aarch64-linux-gnu-g++")
        reported_path = self.root / "pkg-config-libdir"
        self.command("premake4", f'printf "%s\\n" "$PKG_CONFIG_LIBDIR" > "{reported_path}"')
        self.command("make", "exit 0")
        self.env.pop("PKG_CONFIG_LIBDIR", None)
        args = ("sample", "--arch", "aarch64", "--source-dir", self.source, "--output-dir", self.output)
        self.run_script("linux/build.app.sh", *args)
        self.assertEqual(reported_path.read_text().strip(),
                         "/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig")

        self.env["PKG_CONFIG_LIBDIR"] = "/custom/target/pkgconfig"
        self.run_script("linux/build.app.sh", *args)
        self.assertEqual(reported_path.read_text().strip(), self.env["PKG_CONFIG_LIBDIR"])

    def test_anylinux_is_additional_and_keeps_conventional_runtime(self):
        self.command("uname", '[ "$1" != -s ] || { echo Linux; exit; }; echo x86_64')
        self.env["QUICK_SHARUN"] = str(self.commands / "quick-sharun")
        self.env["UPINFO"] = "gh-releases-zsync|example|sample|nightly|sample-anylinux-*-x86_64.AppImage.zsync"
        companion = Path(self.runtime.name) / "libdecor-0.so.0"
        companion.write_text("SDL companion")
        pipewire = Path(self.runtime.name) / "libpipewire-0.3.so.0"
        pipewire.write_text("PipeWire client")
        self.command("ldconfig", f'echo "libcrypt.so.1 (libc6,x86-64) => {self.crypt}"\n'
                     f'echo "libfontconfig.so.1 (libc6,x86-64) => {self.fontconfig}"\n'
                     f'echo "libdbus-1.so.3 (libc6,x86-64) => {self.dbus}"\n'
                     f'echo "libpipewire-0.3.so.0 (libc6,x86-64) => {pipewire}"\n'
                     f'echo "libdecor-0.so.0 (libc6,x86-64) => {companion}"')
        self.command("quick-sharun", '''
[ "$APPIMAGE_ARCH" = x86_64 ]
[ "$DEPLOY_OPENGL" = 1 ] && [ "$ANYLINUX_LIB" = 1 ]
[ "$DEPLOY_SDL" = 0 ] && [ "$DEPLOY_PULSE" = 1 ] && [ "$DEPLOY_COMMON_LIBS" = 1 ]
[ "$DEPLOY_PIPEWIRE" = 1 ]
if [ "$1" = --make-appimage ]; then
    [ -f "$APPDIR/bin/assets/ui/theme.css" ]
    [ -f "$APPDIR/shared/bin/assets/ui/theme.css" ]
    [ "$(cat "$APPDIR/shared/bin/sample.bin")" = patched ]
    [ -f "$APPDIR/.DirIcon" ]
    [ "$(cat "$APPDIR/lib/ld-linux-x86-64.so.2")" = 'x86-64 loader' ]
    [ "$(cat "$APPDIR/lib/libc.so.6")" = 'x86-64 libc' ]
    cat "$APPDIR/selected-sdl" > "$OUTPATH/$OUTNAME"
    printf '%s\\n' "$UPINFO" > "$OUTPATH/$OUTNAME.zsync"
else
    [ "$MAIN_BIN" = sample.bin ]
    [ -f "$DESKTOP" ] && [ -f "$ICON" ]
    [ -f "$2" ] && [ -f "$3" ]
    selected_sdl=
    selected_crypt=
    selected_fontconfig=
    selected_dbus=
    selected_pipewire=
    selected_companion=
    for input do
        [ "${input##*/}" != "$EEPP_TEST_SDL_NAME" ] || selected_sdl=$input
        [ "${input##*/}" != libcrypt.so.1 ] || selected_crypt=$input
        [ "${input##*/}" != libfontconfig.so.1 ] || selected_fontconfig=$input
        [ "${input##*/}" != libdbus-1.so.3 ] || selected_dbus=$input
        [ "${input##*/}" != libpipewire-0.3.so.0 ] || selected_pipewire=$input
        [ "${input##*/}" != libdecor-0.so.0 ] || selected_companion=$input
    done
    [ -n "$selected_sdl" ]
    [ "$(cat "$selected_sdl")" = "$EEPP_TEST_SDL_RUNTIME" ]
    [ "$(cat "$selected_companion")" = 'SDL companion' ]
    [ "$(cat "$selected_crypt")" = 'glibc libcrypt' ]
    [ "$(cat "$selected_fontconfig")" = 'glibc fontconfig' ]
    [ "$(cat "$selected_dbus")" = 'glibc dbus' ]
    [ "$(cat "$selected_pipewire")" = 'PipeWire client' ]
    mkdir -p "$APPDIR/bin" "$APPDIR/shared/bin"
    mkdir -p "$APPDIR/lib/64"
    echo 'x86-64 loader' > "$APPDIR/lib/64/ld-linux-x86-64.so.2"
    echo 'x86-64 libc' > "$APPDIR/lib/64/libc.so.6"
    echo 'i386 libc' > "$APPDIR/lib/libc.so.6"
    cp "$selected_sdl" "$APPDIR/selected-sdl"
    cp "$ICON" "$APPDIR/.DirIcon"
    echo patched > "$APPDIR/shared/bin/sample.bin"
fi
''')
        # Reuse the output directory to cover backend changes and SDL upgrades;
        # neither the host's SDL nor an earlier build's runtime may replace it.
        for backend, library, payload in (
            ("SDL2", "libSDL2-2.0.so.0", "SDL2 selected runtime"),
            ("SDL3", "libSDL3.so.0", "SDL3 selected runtime"),
            ("SDL3", "libSDL3.so.0", "SDL3 updated runtime"),
        ):
            with self.subTest(backend=backend, runtime=payload):
                runtime = Path(self.runtime.name) / library
                runtime.write_text(payload)
                self.command("ldd", f'echo "{library} => {runtime} (0x1)"')
                self.env["EEPP_TEST_SDL_NAME"] = library
                self.env["EEPP_TEST_SDL_RUNTIME"] = payload
                self.package("linux", "--backend", backend, "--anylinux")
                self.assertTrue((self.output / "sample-linux-1.2.3-x86_64.AppImage").is_file())
                self.assertEqual((self.output / "sample-anylinux-1.2.3-x86_64.AppImage").read_text(), payload)
                for flavor in ("linux", "anylinux"):
                    metadata = self.output / f"sample-{flavor}-1.2.3-x86_64.AppImage.zsync"
                    self.assertEqual(metadata.read_text().strip(), self.env["UPINFO"])
                with tarfile.open(self.output / "sample-linux-1.2.3-x86_64.tar.gz") as package:
                    self.assertEqual(package.extractfile("sample/sample.bin").read(),
                                     (self.source / "sample").read_bytes())
                    self.assertEqual(package.extractfile("sample/libs/libeepp.so").read(), b"eepp runtime")
                    self.assertEqual(package.extractfile(f"sample/libs/{library}").read(), payload.encode())
                    other = "libSDL3.so.0" if backend == "SDL2" else "libSDL2-2.0.so.0"
                    self.assertNotIn(f"sample/libs/{other}", package.getnames())
                self.assertFalse((self.output / "sample.app/shared").exists())

    def test_anylinux_requires_supported_native_linux(self):
        self.command("uname", '[ "$1" != -s ] || { echo Linux; exit; }; echo x86_64')
        result = self.package("linux", "--arch", "arm64", "--anylinux", check=False)
        self.assertIn("requires a native build", result.stdout)
        self.assertNotEqual(result.returncode, 0)
        result = self.package("linux", "--arch", "x86", "--anylinux", check=False)
        self.assertIn("requires x86_64 or arm64", result.stdout)
        self.assertNotEqual(result.returncode, 0)
        result = self.package("freebsd", "--anylinux", check=False)
        self.assertIn("requires Linux", result.stdout)
        self.assertNotEqual(result.returncode, 0)

    def test_anylinux_failure_preserves_standard_packages(self):
        self.command("uname", '[ "$1" != -s ] || { echo Linux; exit; }; echo aarch64')
        self.env["QUICK_SHARUN"] = str(self.commands / "quick-sharun")
        self.command("quick-sharun", '[ "$APPIMAGE_ARCH" = aarch64 ] && [ "$ARCH" = arm64 ] || exit 43\nexit 42')
        result = self.package("linux", "--arch", "arm64", "--backend", "SDL3", "--anylinux", check=False)
        self.assertEqual(result.returncode, 42, result.stdout)
        for suffix in ("AppImage", "tar.gz"):
            self.assertTrue((self.output / f"sample-linux-1.2.3-arm64.{suffix}").is_file())

    def test_anylinux_rejects_loader_without_argv0(self):
        self.command("uname", '[ "$1" != -s ] || { echo Linux; exit; }; echo x86_64')
        self.command("getconf", 'echo "glibc 2.31"')
        self.env["QUICK_SHARUN"] = str(self.commands / "must-not-run")
        result = self.package("linux", "--backend", "SDL3", "--anylinux", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("requires glibc >= 2.33", result.stdout)
        self.assertIn("found glibc 2.31", result.stdout)

    def test_anylinux_requires_bundled_libcrypt(self):
        self.command("uname", '[ "$1" != -s ] || { echo Linux; exit; }; echo x86_64')
        self.command("ldconfig", 'exit 0')
        self.env["QUICK_SHARUN"] = str(self.commands / "quick-sharun")
        self.command("quick-sharun", 'echo "Deployment must not start"; exit 42')
        result = self.package("linux", "--backend", "SDL3", "--anylinux", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("requires the build host's libcrypt.so.1", result.stdout)
        self.assertNotIn("Deployment must not start", result.stdout)

    def test_anylinux_requires_bundled_fontconfig(self):
        self.command("uname", '[ "$1" != -s ] || { echo Linux; exit; }; echo x86_64')
        self.command("ldconfig", f'echo "libcrypt.so.1 (libc6,x86-64) => {self.crypt}"')
        self.env["QUICK_SHARUN"] = str(self.commands / "quick-sharun")
        self.command("quick-sharun", 'echo "Deployment must not start"; exit 42')
        result = self.package("linux", "--backend", "SDL3", "--anylinux", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("requires the build host's libfontconfig.so.1", result.stdout)
        self.assertNotIn("Deployment must not start", result.stdout)

    def test_anylinux_requires_explicit_dbus(self):
        self.command("uname", '[ "$1" != -s ] || { echo Linux; exit; }; echo x86_64')
        self.command("ldconfig", f'echo "libcrypt.so.1 (libc6,x86-64) => {self.crypt}"\n'
                     f'echo "libfontconfig.so.1 (libc6,x86-64) => {self.fontconfig}"')
        self.env["QUICK_SHARUN"] = str(self.commands / "quick-sharun")
        self.command("quick-sharun", 'echo "Deployment must not start"; exit 42')
        result = self.package("linux", "--backend", "SDL3", "--anylinux", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("requires the build host's libdbus-1.so.3", result.stdout)
        self.assertNotIn("Deployment must not start", result.stdout)

    def test_anylinux_file_manager_runtime_roots(self):
        self.command("uname", "echo x86_64")
        self.package("linux", "--backend", "SDL3")
        staging = self.output / "sample.app"
        for source, target in (("sample.bin", "eefm.bin"), ("sample.png", "eefm.png"),
                               ("sample.desktop", "eefm.desktop")):
            shutil.copy2(staging / source, staging / target)
        roots = (self.crypt, self.fontconfig, self.dbus,
                 Path(self.runtime.name) / "libturbojpeg.so.0",
                 Path(self.runtime.name) / "libarchive.so.13")
        for library in roots[3:]:
            library.write_text(library.name)
        self.command("ldconfig", "\n".join(f'echo "{lib.name} => {lib}"' for lib in roots))
        self.env["QUICK_SHARUN"] = str(self.commands / "quick-sharun")
        self.command("quick-sharun", '''
if [ "$1" = --make-appimage ]; then
    touch "$OUTPATH/$OUTNAME"
else
    found=
    for input do found="$found ${input##*/}"; done
    case "$found" in *libturbojpeg.so.0*) ;; *) exit 41 ;; esac
    case "$found" in *libarchive.so.13*) ;; *) exit 42 ;; esac
    mkdir -p "$APPDIR/bin" "$APPDIR/shared/bin"
fi
''')
        self.run_script("scripts/package-anylinux.sh", "eefm", staging, self.output, "nightly", "x86_64")
        self.assertTrue((self.output / "eefm-anylinux-nightly-x86_64.AppImage").is_file())

    def test_requested_update_metadata_is_required(self):
        self.command("uname", '[ "$1" != -s ] || { echo Linux; exit; }; echo x86_64')
        self.env["UPINFO"] = "zsync|https://example.com/sample.AppImage.zsync"
        self.output.mkdir()
        (self.output / "sample-linux-1.2.3-x86_64.AppImage.zsync").write_text("stale metadata")
        self.command("appimagetool", 'shift 2; touch "$2"')
        result = self.package("linux", "--backend", "SDL3", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("did not generate .zsync", result.stdout)
        self.command("appimagetool", 'shift 2; touch "$2"; echo metadata > "$2.zsync"')
        self.env["QUICK_SHARUN"] = str(self.commands / "quick-sharun")
        self.command("quick-sharun", '''
if [ "$1" = --make-appimage ]; then
    touch "$OUTPATH/$OUTNAME"
else
    mkdir -p "$APPDIR/bin" "$APPDIR/shared/bin"
fi
''')
        result = self.package("linux", "--backend", "SDL3", "--anylinux", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("update metadata was not produced", result.stdout)

    def test_freebsd_version_and_fresh_staging(self):
        self.package("freebsd", "--backend", "SDL3")
        (self.output / "sample.app/stale").touch()
        self.package("freebsd", "--backend", "SDL3")
        with tarfile.open(self.output / "sample-freebsd-1.2.3-x86_64.tar.gz") as package:
            self.assertNotIn("sample/stale", package.getnames())
            self.assertIn("sample/sample", package.getnames())

    def test_haiku_packages_selected_sdl3_runtime(self):
        system_runtime = Path(self.runtime.name) / "libSDL3.so.0"
        prefix = self.root / "sdl3/lib"
        prefix.mkdir(parents=True)
        runtime = prefix / system_runtime.name
        runtime.write_text("selected SDL3")
        self.command("pkg-config", f'echo "{prefix}"')
        self.command("findpaths", f'echo "{system_runtime}"')
        self.package("haiku")
        with tarfile.open(self.output / "sample-haiku-1.2.3-x86_64.tar.gz") as package:
            self.assertEqual(package.extractfile("sample/lib/libSDL3.so.0").read(), b"selected SDL3")

    def test_haiku_packages_tray_addon_beside_executable(self):
        self.command("pkg-config", "exit 1")
        self.command("findpaths", f'echo "{Path(self.runtime.name) / "libSDL3.so.0"}"')
        addon = "libeepp-systray-deskbar.so"
        archive = self.output / "sample-haiku-1.2.3-x86_64.tar.gz"
        self.package("haiku")
        with tarfile.open(archive) as package:
            self.assertNotIn(f"sample/{addon}", package.getnames())
        with open(self.source / "sample", "ab") as executable:
            executable.write(b"\0" + addon.encode() + b"\0")
        result = self.package("haiku", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn(f"Missing {addon}", result.stdout)
        libraries = self.root / "libs/haiku"
        libraries.mkdir(parents=True)
        for directory in (libraries, self.source):
            (directory / addon).write_text(str(directory))
            self.package("haiku")
            with tarfile.open(archive) as package:
                self.assertEqual(package.extractfile(f"sample/{addon}").read(), str(directory).encode())

    def test_native_sdl_lookup_drains_ldd_output(self):
        finished = self.root / "ldd-finished"
        for backend, name in (("SDL2", "libSDL2-2.0.so.0"), ("SDL3", "libSDL3.so.0")):
            runtime = Path(self.runtime.name) / name
            runtime.write_text(backend)
            # Output beyond the pipe buffer makes an early awk exit reliably cause SIGPIPE.
            self.command("ldd", f'''
echo '{name} => {runtime} (0x1)'
i=0
while [ "$i" -lt 5000 ]; do
    echo 'libother.so.0 => /usr/lib/libother.so.0 (0x2)'
    i=$((i + 1))
done
echo '{name} => /missing/duplicate-runtime (0x3)'
touch "{finished}"
''')
            with self.subTest(backend=backend):
                self.package("freebsd", "--backend", backend)
                self.assertTrue(finished.exists())
                finished.unlink()
                with tarfile.open(self.output / "sample-freebsd-1.2.3-x86_64.tar.gz") as package:
                    self.assertEqual(package.extractfile(f"sample/libs/{name}").read(), backend.encode())

        # The SDK's native SDL3 lookup must also let ldd finish writing.
        self.prepare_sdk_headers()
        (self.root / "docs/articles").mkdir(parents=True)
        libraries = self.root / "libs/linux"
        libraries.mkdir(parents=True)
        shutil.copy2(self.source / "libeepp.so", libraries)
        shared_modules = ("eterm", "maps", "physics", "vfs", "globalshortcuts", "systray")
        for module in shared_modules:
            (libraries / f"libeepp-{module}.so").write_text(module)
        (libraries / "libeepp-globalshortcuts-static.a").write_text("static shortcuts")
        (libraries / "libeepp-dbus-static.a").write_text("static dbus")
        self.run_script("scripts/package_sdk.sh", "linux", "x86_64")
        self.assertTrue(finished.exists())
        with tarfile.open(self.root / "projects/linux/sdk/eepp-sdk-linux-x86_64-nightly.tar.gz") as package:
            self.assertEqual(package.extractfile("eepp-sdk/bin/libSDL3.so.0").read(), b"SDL3")
            header = package.extractfile("eepp-sdk/include/amalgamate/eepp.hpp").read()
            self.assertIn(b"struct SDKHeaderFixture {};", header)
            self.assertNotIn(b"#include <eepp/sdk-fixture.hpp>", header)
            for module in shared_modules:
                library = f"libeepp-{module}.so"
                for directory in ("bin", "libs/linux/x86_64"):
                    self.assertEqual(package.extractfile(f"eepp-sdk/{directory}/{library}").read(),
                                     module.encode())
            for header in (
                "eterm/terminal/terminalsession.hpp",
                "eepp/maps/tilemap.hpp",
                "eepp/physics/moment.hpp",
                "eepp/thirdparty/chipmunk/chipmunk.h",
                "eepp/vfs/path.hpp",
                "eepp/globalshortcuts/service.hpp",
            ):
                self.assertIn(f"eepp-sdk/include/{header}", package.getnames())
            self.assertEqual(package.extractfile(
                "eepp-sdk/libs/linux/x86_64/libeepp-globalshortcuts-static.a").read(),
                b"static shortcuts")
            self.assertEqual(package.extractfile(
                "eepp-sdk/libs/linux/x86_64/libeepp-dbus-static.a").read(),
                b"static dbus")

        # Keep reporting real ldd failures even when its output includes a matching library.
        self.command("ldd", f"echo 'libSDL3.so.0 => {runtime} (0x1)'\nexit 3")
        self.assertEqual(self.package("freebsd", "--backend", "SDL3", check=False).returncode, 3)
        self.assertEqual(self.run_script("scripts/package_sdk.sh", "linux", "x86_64",
                                         check=False).returncode, 3)

    def test_mingw_zip(self):
        for name in ("sample.exe", "eepp.dll", "SDL3.dll"):
            (self.source / name).write_text(name)
        self.package("mingw32", "--backend=SDL3")
        with zipfile.ZipFile(self.output / "sample-windows-1.2.3-x86_64.zip") as package:
            self.assertIn("sample/sample.exe", package.namelist())
            self.assertIn("sample/SDL3.dll", package.namelist())
            self.assertNotIn("sample/SDL2.dll", package.namelist())

    def test_mingw_sdk_module_libraries(self):
        self.prepare_sdk_headers()
        (self.root / "docs/articles").mkdir(parents=True)
        (self.source / "SDL3.dll").write_text("SDL3")
        libraries = self.root / "libs/windows/x86_64"
        libraries.mkdir(parents=True)
        modules = ("eepp", "eepp-eterm", "eepp-maps", "eepp-physics", "eepp-vfs")
        for module in modules:
            (libraries / f"{module}.dll").write_text(module)

        for archive_format in ("premake5", "premake4"):
            with self.subTest(archive_format=archive_format):
                for module in modules:
                    name = f"{module}.lib" if archive_format == "premake5" else f"lib{module}.a"
                    (libraries / name).write_text("import " + module)
                self.run_script("scripts/package_sdk.sh", "windows", "x86_64")
                sdk = self.root / "projects/windows/sdk/eepp-sdk-windows-x86_64-mingw-nightly.zip"
                with zipfile.ZipFile(sdk) as package:
                    self.assertIn(b"struct SDKHeaderFixture {};",
                                  package.read("eepp-sdk/include/amalgamate/eepp.hpp"))
                    for module in modules:
                        for directory in ("bin", "libs/windows/x86_64"):
                            self.assertEqual(package.read(f"eepp-sdk/{directory}/{module}.dll"),
                                             module.encode())
                        name = f"{module}.lib" if archive_format == "premake5" else f"lib{module}.a"
                        self.assertEqual(package.read(f"eepp-sdk/libs/windows/x86_64/{name}"),
                                         ("import " + module).encode())
                        (libraries / name).unlink()

    def test_platforms_list_limits_packages(self):
        self.command("file", "echo PE32")
        self.prepare_sdk_headers()
        (self.root / "docs/articles").mkdir(parents=True)
        (self.root / "libs/windows/x86_64").mkdir(parents=True)
        for name in ("sample.exe", "eepp.dll", "SDL3.dll"):
            (self.source / name).write_text(name)
        sdk = self.root / "projects/windows/sdk/eepp-sdk-windows-x86_64-mingw-nightly.zip"
        for platforms, packaged in (("linux\r\nfreebsd\r\n", False), ("# Comment\nwindows\n", True)):
            with self.subTest(platforms=platforms):
                (self.app / "platforms.list").write_bytes(platforms.encode())
                for target, supported in (("mingw32", packaged), ("freebsd", not packaged)):
                    result = self.package(target, check=False)
                    self.assertEqual(result.returncode == 0, supported, result.stdout)
                    if not supported:
                        self.assertIn("sample is not packaged for", result.stdout)
                self.run_script("scripts/package_sdk.sh", "windows", "x86_64")
                with zipfile.ZipFile(sdk) as package:
                    self.assertEqual("eepp-sdk/bin/sample.exe" in package.namelist(), packaged)

    def test_invalid_cli_and_version(self):
        for args in (("--version",), ("--arch", "invalid"), ("--unknown",), ("--version", "../bad")):
            self.assertNotEqual(self.package("linux", *args, check=False).returncode, 0)
        (self.app / "version.hpp").write_text("#define SAMPLE_MAJOR_VERSION invalid\n")
        self.assertNotEqual(self.package("linux", check=False).returncode, 0)

    def test_macos_dmg_retries_only_resource_busy(self):
        (self.output / "sample.app").mkdir(parents=True)
        image = self.output / "sample-macos-1.2.3-x86_64.dmg"
        attempts = self.root / "dmg-attempts"
        temporary_image = self.root / "dmg-temporary-path"
        self.command("sleep", "exit 0")
        self.command("hdiutil", f'''
case " $* " in *' -fs HFS+ '*) ;; *) echo 'Expected HFS+ image' >&2; exit 9 ;; esac
count=$(cat "{attempts}" 2>/dev/null || echo 0)
count=$((count + 1))
echo "$count" > "{attempts}"
for image do :; done
printf '%s' "$image" > "{temporary_image}"
printf partial > "$image"
case "$EEPP_TEST_DMG_FAILURE" in
    busy) [ "$count" -gt 2 ] || {{ echo 'hdiutil: create failed - Resource busy' >&2; exit 16; }} ;;
    always-busy) echo 'hdiutil: create failed - Resource busy' >&2; exit 16 ;;
    other) echo 'hdiutil: create failed - Permission denied' >&2; exit 7 ;;
esac
printf complete > "$image"
''')
        for failure, expected_attempts, status in (("busy", 3, 0), ("always-busy", 3, 16),
                                                   ("other", 1, 7)):
            with self.subTest(failure=failure):
                attempts.unlink(missing_ok=True)
                image.write_text("previous image")
                self.env["EEPP_TEST_DMG_FAILURE"] = failure
                result = self.run_script("macos/create.dmg.sh", "sample", "--arch", "x86_64",
                                         "--output-dir", self.output, check=False)
                self.assertEqual(result.returncode, status, result.stdout)
                self.assertEqual(int(attempts.read_text()), expected_attempts)
                self.assertEqual(image.read_text(), "complete" if status == 0 else "previous image")
                self.assertFalse(Path(temporary_image.read_text()).exists())

    def test_macos_multi_app_dmg(self):
        calls = self.root / "app-calls"
        # Isolate orchestration from compilation, signing and disk-image creation.
        (self.root / "projects/macos/build.app.sh").write_text(
            '#!/bin/bash\nset -eu\nprintf "%s\\n" "$@" >> "$EEPP_TEST_APP_CALLS"\n'
            '[ "$1" != "${EEPP_TEST_FAIL_APP:-}" ] || exit 7\n'
        )
        self.env["EEPP_TEST_APP_CALLS"] = str(calls)
        options = ["--skip-build", "--output-dir", str(self.output), "--version", "nightly"]
        for selection, expected in (
            (["eproc", "ecode", "eeiv"], ["eproc", "ecode", "eeiv"]),
            (["all"], ["ecode", "eefm", "eeiv", "eproc", "eeclip"]),
            (["eeiv"], ["eeiv"]),
        ):
            with self.subTest(selection=selection):
                calls.unlink(missing_ok=True)
                self.run_script("macos/build.and.create.dmg.sh", *selection, *options)
                self.assertEqual(calls.read_text().splitlines(),
                                 [arg for app in expected for arg in [app, "--dmg", *options]])
        calls.unlink()
        self.env["EEPP_TEST_FAIL_APP"] = "eefm"
        result = self.run_script("macos/build.and.create.dmg.sh", "all", check=False)
        self.assertEqual(result.returncode, 7, result.stdout)
        self.assertEqual(calls.read_text().splitlines(), ["ecode", "--dmg", "eefm", "--dmg"])
        calls.unlink()
        for args in ((), ("--skip-build",)):
            self.assertNotEqual(self.run_script("macos/build.and.create.dmg.sh", *args,
                                               check=False).returncode, 0)
        self.run_script("macos/build.and.create.dmg.sh", "--help")
        self.assertFalse(calls.exists())

    @unittest.skipUnless(
        platform.system() == "Darwin" and os.environ.get("EEPP_TEST_SDL3_DYLIB")
        and shutil.which("premake5"),
        "Set EEPP_TEST_SDL3_DYLIB to check unsigned Mach-O bundle signing",
    )
    def test_macos_signs_unsigned_dependencies_before_app(self):
        binary = self.source / "sample"
        runtime = self.source / "zz-runtime.dylib"
        shutil.copyfile(shutil.which("premake5"), binary)
        shutil.copyfile(os.environ["EEPP_TEST_SDL3_DYLIB"], runtime)
        binary.chmod(0o755)
        # A real Mach-O dependency after the main executable in directory order exposes
        # codesign treating that executable as its enclosing bundle before the dylib is signed.
        for command in (
            ["install_name_tool", "-change",
             "/System/Library/Frameworks/CoreServices.framework/Versions/A/CoreServices",
             "@rpath/zz-runtime.dylib", str(binary)],
            ["install_name_tool", "-id", "@rpath/zz-runtime.dylib", str(runtime)],
        ):
            subprocess.run(command, check=True, capture_output=True)
        # Emulate unsigned Intel outputs after relocation, immediately before signing.
        # Removing a signature earlier can make install_name_tool reject Homebrew binaries.
        self.command("xattr", '''
/usr/bin/xattr "$@"
/usr/bin/codesign --remove-signature "$2/Contents/MacOS/sample"
/usr/bin/codesign --remove-signature "$2/Contents/MacOS/zz-runtime.dylib"
''')
        self.package("macos", "--arch", platform.machine())
        bundle = self.output / "sample.app"
        self.assertTrue((bundle / "Contents/MacOS/zz-runtime.dylib").is_file())
        subprocess.run(["codesign", "--verify", "--deep", "--strict", str(bundle)],
                       check=True, capture_output=True)

    @unittest.skipUnless(
        platform.system() in ("Darwin", "Linux", "FreeBSD")
        and os.environ.get("EEPP_TEST_RESOURCE_BINARY"),
        "Set EEPP_TEST_RESOURCE_BINARY to the native unit-test executable",
    )
    def test_native_packaged_resource_paths(self):
        binary = Path(os.environ["EEPP_TEST_RESOURCE_BINARY"]).resolve()
        caller = self.root / "caller"
        (caller / "assets").mkdir(parents=True)
        env = dict(self.env)
        env["EEPP_TEST_RESOURCE_CWD"] = str(caller)
        library_path = "DYLD_LIBRARY_PATH" if platform.system() == "Darwin" else "LD_LIBRARY_PATH"
        env[library_path] = os.pathsep.join(
            filter(None, (str(binary.parent), str(binary.parent.parent), env.get(library_path)))
        )

        def check(executable, expected, appdir=None):
            env.pop("APPDIR", None)
            if appdir:
                env["APPDIR"] = str(appdir)
            env["EEPP_TEST_RESOURCE_PATH"] = str(expected) + "/"
            result = subprocess.run(
                [str(executable), "--filter=SystemPath.resourcePathUsesExpectedDirectory"],
                env=env, cwd=caller, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            )
            self.assertEqual(result.returncode, 0, result.stdout)
            self.assertIn("[  PASSED  ] 1 tests.", result.stdout)

        ordinary = self.root / "ordinary"
        (ordinary / "assets").mkdir(parents=True)
        shutil.copy2(binary, ordinary / "resource-tests")
        # Ordinary executables ignore both APPDIR and unrelated assets in the caller's cwd.
        check(ordinary / "resource-tests", ordinary, caller)
        (ordinary / "assets").rmdir()
        check(ordinary / "resource-tests", ordinary, caller)

        if platform.system() == "Darwin":
            bundle = self.root / "renamed-tool.app/Contents"
            executable_dir = bundle / "MacOS"
            resources = bundle / "Resources"
            executable_dir.mkdir(parents=True)
            (resources / "assets").mkdir(parents=True)
            shutil.copy2(binary, executable_dir / "resource-tests")
            check(executable_dir / "resource-tests", resources)
            (executable_dir / "assets").mkdir()
            check(executable_dir / "resource-tests", resources)
            (resources / "assets").rmdir()
            check(executable_dir / "resource-tests", executable_dir)
        else:
            appdir = self.root / ".mount_resource-test"
            executable_dir = appdir / "usr/bin"
            (executable_dir / "assets").mkdir(parents=True)
            (appdir / "assets").mkdir()
            shutil.copy2(binary, executable_dir / "resource-tests")
            check(executable_dir / "resource-tests", executable_dir, appdir)
            (executable_dir / "assets").rmdir()
            check(executable_dir / "resource-tests", appdir, appdir)
            check(executable_dir / "resource-tests", caller)
            (caller / "assets").rmdir()
            check(executable_dir / "resource-tests", executable_dir)

    @unittest.skipUnless(
        platform.system() == "Darwin" and os.environ.get("EEPP_TEST_SDL3_DYLIB")
        and shutil.which("premake5"),
        "Set EEPP_TEST_SDL3_DYLIB to run the native macOS SDK/DMG check",
    )
    def test_macos_sdk_apps_and_dmg(self):
        # Premake is a small native executable with no non-system dependencies.
        # Apple's /usr/bin tools use arm64e, which differs from app builds' arm64.
        minimal_bundle = self.source / "sample.app/Contents/MacOS"
        minimal_bundle.mkdir(parents=True)
        (self.source / "sample").unlink()
        shutil.copyfile(shutil.which("premake5"), minimal_bundle / "sample")
        (minimal_bundle / "sample").chmod(0o755)
        second = self.root / "src/tools/second"
        shutil.copytree(self.app, second)
        (second / "version.hpp").write_text(
            (second / "version.hpp").read_text().replace("SAMPLE_", "SECOND_")
        )
        shutil.copy2(minimal_bundle / "sample", self.source / "second")
        vendor = self.root / "sdl3"
        (vendor / "lib").mkdir(parents=True)
        shutil.copy2(os.environ["EEPP_TEST_SDL3_DYLIB"], vendor / "lib/libSDL3.0.dylib")
        self.command("pkg-config", f'echo "{vendor}/lib"')
        self.prepare_sdk_headers()
        (self.root / "docs/articles").mkdir(parents=True)
        (self.root / "libs/macosx").mkdir(parents=True)
        arch = platform.machine()
        self.run_script("scripts/package_sdk.sh", "macos", arch, "--version", "eepp-9.8.7")
        sdk = self.root / "projects/macos/sdk"
        self.assertTrue((sdk / f"sample-macos-9.8.7-{arch}.dmg").is_file())
        self.assertTrue((sdk / f"second-macos-9.8.7-{arch}.dmg").is_file())
        bundle = sdk / "eepp-sdk/Applications/sample.app"
        plist = plistlib.loads((bundle / "Contents/Info.plist").read_bytes())
        self.assertEqual(plist["CFBundleShortVersionString"], "1.2.3")
        self.assertTrue((bundle / "Contents/MacOS/assets/ui/theme.css").is_file())
        subprocess.run(["codesign", "--verify", "--deep", "--strict", str(bundle)], check=True)
        with tarfile.open(sdk / f"eepp-sdk-macos-{arch}-9.8.7.tar.gz") as package:
            self.assertIn("eepp-sdk/Applications/sample.app/Contents/MacOS/sample", package.getnames())
            self.assertIn("eepp-sdk/Applications/second.app/Contents/MacOS/second", package.getnames())


class RegisteredApplications(unittest.TestCase):
    """The packagers find the tools by their manifests: check that each has what they need."""

    def manifest(self, path):
        for line in path.read_text().splitlines():
            if line.startswith("@include "):
                yield from self.manifest(path.parent / line[len("@include "):])
            elif line and not line.startswith("#"):
                yield line.split("|")[0]

    def test_icons_and_assets(self):
        manifests = sorted((ROOT / "src/tools").glob("*/assets.list"))
        self.assertTrue(manifests)
        for path in manifests:
            app = path.parent.name
            with self.subTest(app=app):
                self.assertTrue((path.parent / "version.hpp").is_file())
                assets = list(self.manifest(path))
                macos = list(self.manifest(path.parent / "assets.macos.list"))
                self.assertIn(f"assets/icon/{app}.png", assets)
                self.assertIn(f"assets/icon/{app}.icns", macos)
                windows = [f"assets/icon/{app}{suffix}" for suffix in (".rc", ".ico", ".res", ".x64.res")]
                for asset in assets + macos + windows:
                    self.assertTrue((ROOT / "bin" / asset).exists(), f"Missing {asset}")


@unittest.skipUnless(
    POWERSHELL and (os.name == "nt" or os.environ.get("EEPP_TEST_POWERSHELL")),
    "Windows PowerShell checks require Windows or an explicit EEPP_TEST_POWERSHELL executable",
)
class PowerShellPackaging(PackagingFixture):
    def setUp(self):
        super().setUp()
        for name in ("sample.exe", "sample.pdb", "SDL2.dll", "SDL3.dll"):
            (self.source / name).write_text(name)
        for arch in ("x86_64", "arm64"):
            directory = self.root / "libs/windows" / arch
            directory.mkdir(parents=True)
            (directory / "eepp.dll").write_text(f"eepp-{arch}")

    def package_windows(self, *, app="sample", source=None, script=None, arch="x64",
                        backend="sdl3", version=None, check=True):
        command = [
            POWERSHELL, "-NoProfile", "-NonInteractive", "-File",
            str(script or self.root / "projects/windows/build.app.ps1"),
            "-App", app, "-SkipBuild", "-Arch", arch, "-Backend", backend,
            "-SourceDir", str(source or self.source), "-OutputDir", str(self.output),
        ]
        if version is not None:
            command += ["-Version", version]
        result = subprocess.run(
            command, env=self.env, cwd=self.root, encoding="utf-8", errors="replace",
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60,
        )
        if check:
            self.assertEqual(result.returncode, 0, result.stdout)
        return result

    def test_windows_sdk_module_libraries(self):
        self.prepare_sdk_headers()
        (self.root / "docs/articles").mkdir(parents=True)
        libraries = self.root / "libs/windows/x86_64"
        modules = ("eepp-eterm", "eepp-maps", "eepp-physics", "eepp-vfs")
        for module in modules:
            (libraries / f"{module}.dll").write_text(module)
            (libraries / f"{module}.lib").write_text("import " + module)
        result = subprocess.run(
            [POWERSHELL, "-NoProfile", "-NonInteractive", "-File",
             str(self.root / "projects/scripts/package_sdk.ps1")],
            env=self.env, cwd=self.root, encoding="utf-8", errors="replace",
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60,
        )
        self.assertEqual(result.returncode, 0, result.stdout)
        sdk = self.root / "projects/windows/sdk/eepp-sdk-windows-x86_64-msvc-nightly.zip"
        with zipfile.ZipFile(sdk) as package:
            for module in modules:
                for directory in ("bin", "libs/windows/x86_64"):
                    self.assertEqual(package.read(f"eepp-sdk/{directory}/{module}.dll"),
                                     module.encode())
                self.assertEqual(package.read(f"eepp-sdk/libs/windows/x86_64/{module}.lib"),
                                 ("import " + module).encode())
            self.assertIn(b"struct SDKHeaderFixture {};",
                          package.read("eepp-sdk/include/amalgamate/eepp.hpp"))
            self.assertIn("eepp-sdk/include/eterm/config.hpp", package.namelist())
            self.assertIn("eepp-sdk/include/eepp/vfs/path.hpp", package.namelist())

    def test_windows_platforms_list_limits_packages(self):
        self.prepare_sdk_headers()
        (self.root / "docs/articles").mkdir(parents=True)
        sdk = self.root / "projects/windows/sdk/eepp-sdk-windows-x86_64-msvc-nightly.zip"
        for platforms, packaged in (("linux\nfreebsd\n", False), ("linux\nwindows\n", True)):
            with self.subTest(platforms=platforms):
                (self.app / "platforms.list").write_text(platforms)
                result = self.package_windows(check=False)
                self.assertEqual(result.returncode == 0, packaged, result.stdout)
                if not packaged:
                    self.assertIn("sample is not packaged for windows", result.stdout)
                result = subprocess.run(
                    [POWERSHELL, "-NoProfile", "-NonInteractive", "-File",
                     str(self.root / "projects/scripts/package_sdk.ps1")],
                    env=self.env, cwd=self.root, encoding="utf-8", errors="replace",
                    stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=60,
                )
                self.assertEqual(result.returncode, 0, result.stdout)
                with zipfile.ZipFile(sdk) as package:
                    self.assertEqual("eepp-sdk/bin/sample.exe" in package.namelist(), packaged)

    def test_windows_zip_assets_and_fresh_staging(self):
        self.package_windows()
        archive = self.output / "sample-windows-1.2.3-msvc-x86_64.zip"
        with zipfile.ZipFile(archive) as package:
            self.assertIsNone(package.testzip())
            self.assertTrue({
                "sample/sample.exe", "sample/eepp.dll", "sample/SDL3.dll",
                "sample/assets/ui/theme.css", "sample/assets/icon/sample.png",
                "sample/platform/windows.css",
            } <= set(package.namelist()))
            self.assertEqual(package.read("sample/eepp.dll"), b"eepp-x86_64")
            self.assertEqual(package.read("sample/platform/windows.css"), b"ui/theme.css")
            self.assertNotIn("sample/SDL2.dll", package.namelist())
            self.assertNotIn("sample/assets/icon/sample.icns", package.namelist())
            self.assertNotIn("sample/sample.pdb", package.namelist())
        with zipfile.ZipFile(self.output / "sample-windows-1.2.3-msvc-x86_64-pdb.zip") as symbols:
            self.assertEqual(symbols.read("sample.pdb"), b"sample.pdb")

        (self.output / "sample/stale.txt").touch()
        with zipfile.ZipFile(archive, "a") as package:
            package.writestr("sample/stale-archive.txt", "old package")
        (self.source / "assets/ui/theme.css").write_text("updated theme")
        (self.source / "eepp.dll").write_text("source runtime")
        self.package_windows()
        with zipfile.ZipFile(archive) as package:
            self.assertNotIn("sample/stale.txt", package.namelist())
            self.assertNotIn("sample/stale-archive.txt", package.namelist())
            self.assertEqual(package.read("sample/assets/ui/theme.css"), b"updated theme")
            self.assertEqual(package.read("sample/eepp.dll"), b"source runtime")

    def test_windows_version_label_architecture_and_backend(self):
        self.package_windows(arch="arm64", backend="sdl2", version="nightly")
        with zipfile.ZipFile(self.output / "sample-windows-nightly-msvc-arm64.zip") as package:
            self.assertEqual(package.read("sample/eepp.dll"), b"eepp-arm64")
            self.assertIn("sample/SDL2.dll", package.namelist())
            self.assertNotIn("sample/SDL3.dll", package.namelist())

    def test_windows_missing_asset_and_invalid_versions(self):
        result = self.package_windows(version="../bad", check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Invalid version label", result.stdout)
        (self.source / "assets/ui").rename(self.source / "assets/renamed")
        self.assertNotEqual(self.package_windows(check=False).returncode, 0)
        self.assertFalse(list(self.output.glob("*.zip")))
        (self.app / "version.hpp").write_text("#define SAMPLE_MAJOR_VERSION invalid\n")
        result = self.package_windows(check=False)
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("Missing integer version field", result.stdout)

    @unittest.skipUnless(
        os.environ.get("EEPP_TEST_WINDOWS_APPS"),
        "Set EEPP_TEST_WINDOWS_APPS to package existing Windows application builds",
    )
    def test_windows_built_applications(self):
        apps = [app.strip() for app in os.environ["EEPP_TEST_WINDOWS_APPS"].split(",") if app.strip()]
        self.assertTrue(apps, "EEPP_TEST_WINDOWS_APPS must contain an application name")
        source = Path(os.environ.get("EEPP_TEST_WINDOWS_BIN", ROOT / "bin")).resolve()
        for app in apps:
            with self.subTest(app=app):
                self.package_windows(app=app, source=source,
                                     script=ROOT / "projects/windows/build.app.ps1", version="ci-check")
                with zipfile.ZipFile(self.output / f"{app}-windows-ci-check-msvc-x86_64.zip") as package:
                    self.assertIsNone(package.testzip())
                    for name in (f"{app}.exe", "eepp.dll", "SDL3.dll"):
                        data = package.read(f"{app}/{name}")
                        self.assertTrue(data.startswith(b"MZ"), f"Not a Windows binary: {name}")
                        original = source / name
                        if name == "eepp.dll" and not original.is_file():
                            original = ROOT / "libs/windows/x86_64/eepp.dll"
                        self.assertEqual(data, original.read_bytes())
                    for name in ("assets/ui/breeze.css", "assets/ui/themes/Nocturne.css",
                                 "assets/fonts/DejaVuSansMono.ttf", f"assets/icon/{app}.png"):
                        self.assertEqual(package.read(f"{app}/{name}"), (source / name).read_bytes())


if __name__ == "__main__":
    unittest.main()
