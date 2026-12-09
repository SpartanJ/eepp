"""Stage and verify the ABI-specific files of the MinGW SDKs."""

import argparse
import filecmp
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import zipfile


MODULES = ("eepp", "eepp-eterm", "eepp-vfs", "eepp-maps", "eepp-physics",
           "eepp-globalshortcuts", "eepp-systray")
RUNTIMES = re.compile(r"lib(?:stdc\+\+-\d+|gcc_s_\w+-\d+|winpthread-\d+|c\+\+|unwind)\.dll$")
X64_FORMATS = {"pei-x86-64", "pe-x86-64", "coff-x86-64", "COFF-import-file"}
PROBE_ARG = "eepp SDK ABI probe " + "abcdefgh" * 16


def require(condition, message):
    if not condition:
        raise ValueError(message)


def output(*args):
    return subprocess.check_output(args, text=True, errors="replace")


def read_build_info(path):
    info = json.loads(path.read_text(encoding="utf-8"))
    commit = output("git", "rev-parse", "HEAD").strip()
    require(info["commit"] == commit, "Build outputs are from a different checkout revision")
    require(info["architecture"] == "x86_64" and info["sdl3_version"], "Invalid SDK build metadata")
    return info


def imports(objdump, binary):
    listing = output(objdump, "-p", binary)
    formats = set(re.findall(r"file format (\S+)", listing))
    require(formats and formats <= X64_FORMATS and "PE32+" in listing,
            f"{binary.name} is not an x86-64 PE image")
    return {name.lower() for name in re.findall(r"^\s*DLL Name: (\S+)$", listing, re.I | re.M)
            if name.lower() != binary.name.lower()}


def audit_images(objdump, paths, manifest, system_dir=None):
    runtime_imports = set()
    expected_cpp = "libc++.dll" if manifest["cpp_library"] == "libc++" else "libstdc++-6.dll"
    for binary in sorted(paths):
        dependencies = imports(objdump, binary)
        print(f"{binary.name}: {', '.join(sorted(dependencies))}", flush=True)
        matching_runtime = {name for name in dependencies if RUNTIMES.fullmatch(name)}
        runtime_imports.update(matching_runtime)
        if system_dir:
            for name in sorted(dependencies):
                require(name.startswith(("api-ms-win-", "ext-ms-win-")) or
                        (binary.parent / name).is_file() or (system_dir / name).is_file(),
                        f"{binary.name} imports unavailable DLL {name}")

        # SDL's C interface is shared across variants. Its own CRT does not set
        # the C++ ABI of eepp.
        if binary.name.lower() == "sdl3.dll":
            continue
        if manifest["crt"] == "UCRT":
            require("msvcrt.dll" not in dependencies and
                    ("ucrtbase.dll" in dependencies or
                     any(name.startswith("api-ms-win-crt-") for name in dependencies)),
                    f"{binary.name} does not import UCRT exclusively")
        else:
            require("msvcrt.dll" in dependencies, f"{binary.name} should import MSVCRT")
        if manifest["cpp_runtime_linkage"] == "dynamic":
            llvm_runtime = {"libc++.dll", "libunwind.dll"}
            wrong_runtime = (matching_runtime - llvm_runtime if expected_cpp == "libc++.dll"
                             else matching_runtime & llvm_runtime)
            require(not wrong_runtime, f"{binary.name} imports the wrong C++ runtime: {wrong_runtime}")
            if binary.name.lower() in {"eepp.dll", "sdk-probe.exe"}:
                require(expected_cpp in dependencies, f"{binary.name} must import {expected_cpp}")
        else:
            require(not matching_runtime, f"{binary.name} imports a dynamic MinGW runtime")
    return runtime_imports


def audit_inventory(sdk, objdump, manifest):
    libdir = sdk / "libs/windows/x86_64"
    bindir = sdk / "bin"
    for module in MODULES:
        require((bindir / (module + ".dll")).is_file(), f"Missing {module}.dll")
        require(filecmp.cmp(libdir / (module + ".dll"), bindir / (module + ".dll"), shallow=False),
                f"Mismatched copies of {module}.dll")
        require((libdir / (module + ".lib")).is_file(), f"Missing {module}.lib")
    for name in ("eepp-maps-static", "eepp-physics-static", "eepp-globalshortcuts-static",
                 "eepp-systray-static", "eterm", "languages-syntax-highlighting"):
        require((libdir / (name + ".lib")).is_file(), f"Missing {name}.lib")
    require((bindir / "SDL3.dll").is_file(), "Missing SDL3.dll")
    if manifest["crt"] == "UCRT":
        require((libdir / "libSDL3.dll.a").is_file(), "Missing SDL3 import library")
        header = (sdk / "include/SDL3/SDL_version.h").read_text(encoding="utf-8")
        version = re.findall(r"^#define SDL_(?:MAJOR|MINOR|MICRO)_VERSION\s+(\d+)$", header, re.M)
        require(".".join(version) == manifest["sdl3_version"], "SDL3 headers differ from the manifest")
    for archive in sorted(list(libdir.glob("*.lib")) + list(libdir.glob("*.a"))):
        listing = output(objdump, "-f", archive)
        formats = set(re.findall(r"file format (\S+)", listing))
        # lld import libraries contain x64 COFF descriptors and short import records.
        require(formats - {"COFF-import-file"} and formats <= X64_FORMATS,
                f"{archive.name} is not an x86-64 archive")


def copy_runtimes(bindir, tools, manifest):
    objdump, cxx = tools["OBJDUMP"], tools["CXX"]
    needed = audit_images(objdump, (*bindir.glob("*.exe"), *bindir.glob("*.dll")), manifest)
    copied = set()
    while needed - copied:
        name = min(needed - copied)
        source = Path(output(cxx, "-print-file-name=" + name).strip())
        if not source.is_file() and manifest["cpp_library"] == "libc++":
            # In the upstream bundle the target DLLs sit beside the target library directory.
            compiler_libs = Path(output(cxx, "-print-file-name=libc++.dll.a").strip()).parent
            source = compiler_libs.parent / "bin" / name
        require(source.is_file(), f"The selected compiler could not locate {name}")
        shutil.copy2(source, bindir / name)
        copied.add(name)
        needed.update(audit_images(objdump, [bindir / name], manifest))
    return sorted(copied)


def stage(info_path, sdk):
    manifest = read_build_info(info_path)
    tools = manifest.pop("tools")
    manifest["runtime_dlls"] = copy_runtimes(sdk / "bin", tools, manifest)
    if manifest["crt"] == "UCRT":
        sdl = info_path.parent / "dependencies" / ("SDL3-" + manifest["sdl3_version"])
        target = sdl / "x86_64-w64-mingw32"
        shutil.copy2(target / "lib/libSDL3.dll.a", sdk / "libs/windows/x86_64")
        shutil.copytree(target / "include/SDL3", sdk / "include/SDL3")
        shutil.copy2("LICENSE", sdk / "LICENSE")
        notices = sdk / "LICENSES"
        shutil.copytree("LICENSES", notices, dirs_exist_ok=True)
        shutil.copy2(sdl / "LICENSE.txt", notices / "SDL3.txt")
        runtime_notices = os.environ.get("EEPP_SDK_RUNTIME_NOTICES")
        require(runtime_notices, "Set EEPP_SDK_RUNTIME_NOTICES to the chosen toolchain's notices directory")
        shutil.copytree(runtime_notices, notices, dirs_exist_ok=True)
    audit_inventory(sdk, tools["OBJDUMP"], manifest)
    (sdk / "sdk-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")


def verify(args):
    require(os.name == "nt", "The SDK consumer test must run on native Windows")
    compiler = args.compiler.resolve(strict=True)
    objdump = args.objdump.resolve(strict=True)
    system_root = Path(os.environ["SystemRoot"])
    system_dir = system_root / "System32"
    env = dict(os.environ, PATH=os.pathsep.join(map(str, (system_dir, system_root))))
    compile_env = dict(env, PATH=str(compiler.parent) + os.pathsep + env["PATH"])
    version = subprocess.check_output([compiler, "--version"], text=True, env=compile_env)
    print(version, flush=True)
    print(output(objdump, "--version").splitlines()[0], flush=True)
    if args.compiler_version:
        require(args.compiler_version in version.splitlines()[0], "Unexpected consumer compiler version")
    macros = subprocess.check_output([compiler, "-dM", "-E", "-x", "c++", "-include",
                                      "_mingw.h", "-"], input="", text=True, env=compile_env)
    require(re.search(r"^#define _UCRT(?: |$)", macros, re.M), "The consumer compiler does not target UCRT")
    require(("#define __clang__ 1" in macros) == (args.variant == "llvm-mingw-ucrt"),
            "Unexpected consumer compiler family")
    with args.archive.open("rb") as archive_file:
        checksum = hashlib.file_digest(archive_file, "sha256").hexdigest()
    print(f"SHA-256 {checksum}  {args.archive.name}", flush=True)
    if args.sha256:
        require(checksum == args.sha256.lower(), "The SDK ZIP did not match the build job's hash")

    with tempfile.TemporaryDirectory(prefix="eepp-sdk-") as work:
        with zipfile.ZipFile(args.archive) as archive:
            archive.extractall(work)
        sdk = Path(work) / "eepp-sdk"
        manifest = json.loads((sdk / "sdk-manifest.json").read_text(encoding="utf-8"))
        print(json.dumps(manifest, indent=2), flush=True)
        require(manifest["variant"] == args.variant and manifest["architecture"] == "x86_64"
                and manifest["crt"] == "UCRT" and manifest["cpp_runtime_linkage"] == "dynamic",
                "Unexpected SDK manifest")
        require(manifest["cpp_library"] == ("libc++" if args.variant == "llvm-mingw-ucrt" else "libstdc++"),
                "Unexpected SDK C++ library")
        require(manifest["compiler"] and manifest["toolchain_version"] and manifest["sdl3_version"],
                "Incomplete SDK toolchain metadata")
        if args.commit:
            require(manifest["commit"] == args.commit, "The SDK is from a different checkout revision")

        audit_inventory(sdk, objdump, manifest)
        bindir = sdk / "bin"
        dlls = {dll.name.lower() for dll in bindir.glob("*.dll")}
        bundled = {name for name in dlls if RUNTIMES.fullmatch(name)}
        require(dlls == bundled | {"sdl3.dll"} | {module + ".dll" for module in MODULES},
                "Unexpected DLLs in the SDK")
        dependencies = audit_images(objdump, (*bindir.glob("*.exe"), *bindir.glob("*.dll")),
                                    manifest, system_dir)
        require(dependencies == bundled == set(manifest["runtime_dlls"]), "Inconsistent runtime DLL inventory")
        src = Path(work) / "sdk-probe.cpp"
        shutil.copy2(Path(__file__).with_name("windows-sdk-probe.cpp"), src)
        exe = bindir / "sdk-probe.exe"
        libdir = sdk / "libs/windows/x86_64"
        compiler_flags = ["-pthread"] if args.variant == "gcc-ucrt64" else []
        subprocess.run([compiler, "-std=c++20", *compiler_flags, "-fsyntax-only", "-x", "c++",
                        "-I", sdk / "include", "-"], input=(
                            "#include <amalgamate/eepp.hpp>\n"
                            "static_assert(sizeof(EE::System::Clock) > 0);\n"
                        ), text=True, cwd=work, env=compile_env, check=True)
        subprocess.run([compiler, "-std=c++20", *compiler_flags, "-I", sdk / "include", src,
                        libdir / "eepp.lib", libdir / "libSDL3.dll.a", "-o", exe],
                       cwd=work, env=compile_env, check=True)
        dependencies = audit_images(objdump, [exe], manifest, system_dir)
        require(dependencies <= bundled, "Consumer imports a runtime DLL absent from the SDK")
        process = subprocess.run([exe, PROBE_ARG, "second argument"], cwd=work, env=env, timeout=60)
        require(process.returncode == 0, f"SDK probe exited with 0x{process.returncode & 0xffffffff:08x}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    strip_tool = commands.add_parser("strip-tool")
    strip_tool.add_argument("build_info", type=Path)
    strip_tool.add_argument("variant")
    package = commands.add_parser("stage")
    package.add_argument("build_info", type=Path)
    package.add_argument("sdk", type=Path)
    consumer = commands.add_parser("verify")
    consumer.add_argument("archive", type=Path)
    consumer.add_argument("--variant", choices=("gcc-ucrt64", "llvm-mingw-ucrt"), required=True)
    consumer.add_argument("--compiler", type=Path, required=True)
    consumer.add_argument("--objdump", type=Path, required=True)
    consumer.add_argument("--compiler-version")
    consumer.add_argument("--commit")
    consumer.add_argument("--sha256")
    args = parser.parse_args()
    if args.command == "strip-tool":
        info = read_build_info(args.build_info)
        require(info["variant"] == args.variant, "The build directory belongs to a different SDK variant")
        print(info["tools"]["STRIP"])
    elif args.command == "stage":
        stage(args.build_info, args.sdk)
    else:
        verify(args)


if __name__ == "__main__":
    try:
        main()
    except (ValueError, OSError, subprocess.SubprocessError, zipfile.BadZipFile) as error:
        sys.exit(str(error))
