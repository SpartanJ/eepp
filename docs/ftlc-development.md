# Experimental FTLC development workflow

FTLC (Faster Than Light Compiler) is an experimental alternative C/C++ compiler.
The goal here is to measure compilation performance and compatibility on eepp,
not to port eepp to a different runtime or graphics architecture.

The experiment currently targets **Linux x86-64 only**. FTLC is rapidly changing;
a successful source compilation does not establish that a working eepp library or
application can be produced. No FTLC dependency is required by the normal build.

- Project: <https://rysana.com/ftlc>
- Source and releases: <https://github.com/rysana-os/ftlc>
- Open interoperability questions: conventional shared libraries, external ABI,
  callbacks/function pointers across that ABI, `dlopen`, SDL and OpenGL.

## Quick start

Requirements: Python 3.9+, curl, GNU make, git, binutils (including objdump),
a normal Linux x86-64 development environment and an eepp checkout with its
submodules initialized. If you have not already done so, run:

```sh
git submodule update --init --recursive
```

From the eepp checkout root, run:

```sh
python3 projects/scripts/build-eepp-ftlc.py --version 0.4.24
```

Or use the latest upstream release:

```sh
python3 projects/scripts/build-eepp-ftlc.py
```

The script downloads the released `ftlc-x64-linux` binary if necessary and
verifies it against the release's SHA-256 digest/checksum. It uses an installed
`premake5` if available or downloads the same Premake 5.0.0-beta6 Linux build
used by eepp CI. SDL3 and OpenGL headers are sourced from the local development
environment first; if absent, the script downloads the pinned SDL 3.4.22 and
libglvnd 1.7.0 header sources. Other system headers may still require local
development packages. The script does not install OS packages or modify PATH.

You can override the tools or provide a specific header prefix:

```sh
python3 projects/scripts/build-eepp-ftlc.py \
    --ftlc /path/to/ftlc --premake /path/to/premake5 \
    --include /path/to/sdl3/include --jobs 8
```

Passing `--ftlc` uses your local binary instead of downloading a release. Its
version and SHA-256 are recorded. Default jobs are the available logical CPUs;
lower them if memory is constrained. The script uses a fresh output directory for
each run under `$XDG_CACHE_HOME/eepp-ftlc` (or `~/.cache/eepp-ftlc`); choose
another location with `--out`. Downloads are reused between runs.

## What the script builds

1. Generate a separate Premake source view with links to the live checkout.
   Normal generated makefiles, object files, tracked sources and existing
   changes are not modified. Changes in your checkout are visible on the next run.
2. Generate the SDL3 static build:
   `premake5 --with-static-eepp --with-backend=SDL3 gmake`.
3. Read a forced dry run of the `eepp-static` target, including its dependencies,
   and validate the number of source recipes against the generated makefiles.
   Retain each source's definitions, language standard and include paths.
   FTLC cannot provide GCC's conventional PIC/visibility behavior, so the
   corresponding options are dropped. It uses its own libc/STL; the broad
   host libc include root is not passed through.
4. Attempt FTLC `-c` for each TU to make a source/metadata package with the
   original target-specific flags. These packages **are not native object
   files**; package creation is reported separately and is not a compilation
   speed measurement.
5. Request native code generation for the complete set in one FTLC invocation
   with `-S --facts=...`. If packages fail, attempt the entire compatible
   subset, recording all omissions. This is a diagnostic native-code build,
   not a functional static SDK. Even successful whole-program codegen can
   omit unused code through dead-code elimination.
6. Repeat native generation for each Premake dependency target, then each
   translation unit independently. The individual pass includes every selected
   source, even those that fail packaging, and records non-runtime function
   counts and emitted native code bytes. This is the useful coverage
   comparison while normal whole-engine compilation is blocked.

A native run reports actual machine code via FTLC's assembly listing and
`--facts`; no assembly is subsequently reassembled. The `-S` path can retain
unresolved symbols and is not a test of runtime compatibility. The independent
pass is particularly important for code that whole-program DCE might remove.
The script deliberately does not fake an SDL or OpenGL backend.

## Iterating locally

```sh
# Fast whole-engine diagnostic (packaging + combined native attempt only)
python3 projects/scripts/build-eepp-ftlc.py --mode full --version 0.4.24

# Compare every TU with a prior coverage run
python3 projects/scripts/build-eepp-ftlc.py --mode units --opt 0 --version 0.4.24
python3 projects/scripts/build-eepp-ftlc.py --mode units --opt 0 --version latest

# Focus on one dependency, without its dependency closure
python3 projects/scripts/build-eepp-ftlc.py --target harfbuzz-static --mode all

# An intentionally reduced experiment (not a whole-engine comparison)
python3 projects/scripts/build-eepp-ftlc.py --target oniguruma-static \
    --exclude '*/mktable.c' --exclude '*/unicode_fold_data.c' --mode groups

# Try a supported alternative Premake configuration
python3 projects/scripts/build-eepp-ftlc.py \
    --premake-arg=--without-text-shaper --mode units
```

Default is `--mode all --opt 3`, `-march=haswell` and disabled result cache.
FTLC 0.4.24 uses its full optimizing pipeline for `-O2` as well as `-O3`; it
does not provide GCC's separate O2 pipeline. Set `--opt 0` for quick compatibility
screening, `--cache` to experiment with the FTLC compiler cache, or
`--march native` to target your own CPU. Compare like-for-like flags, source
sets, compiler versions, jobs and host hardware. The script measures phases
separately, not including download or Premake generation.

An optional `--entry /path/to/main.cpp` attempts a true linked executable from
all selected packages if packaging succeeds. The entry receives the eepp include
root and additional header paths. This is an experiment, not a general
application build system: conventional external libraries are still unavailable
and selected sources might contain their own main (e.g. generated table tools).
A real executable must also be run and tested before declaring compatibility.
Do not use `--entry` as proof that a full static library links.

All outputs are under the printed run directory:

- `manifest.json`: exact selected source paths, original Premake commands and
  translated FTLC flags. `manifest-all.json` is saved when filtering.
- `summary.json`: compiler version/checksum, checkout commit/status,
  optimization, jobs, phase timings, completed/failed/omitted inputs.
- `units.json`: per-source results and native function counts.
- `logs/`: errors and reproducible native command lines.
- `native/`: facts and combined assembly listings.
- `packages/`: FTLC metadata packages, **not** conventional ELF machine code.

Exit status 0 means every requested compile attempt succeeded, 1 means some
compilation or linking attempt failed, and 2 indicates setup/argument errors.
Partial coverage remains useful even when the full build returns 1. Generated
files can be removed from the chosen output directory without touching eepp.

## Baseline as of 2026-12-26

Same eepp commit on both releases:
`346c56634b4c09a71f4f804816363ddaf33a7d7a`.
Linux x86-64 VM, AMD EPYC 9V74, nine logical CPUs, 9.7 GiB RAM, 1,341 Premake
source files across 23 targets.

| Individual compatibility, O0 native code generation | FTLC 0.4.22 | FTLC 0.4.24 |
| --- | ---: | ---: |
| Successful TUs (including legitimate empty output) | 1,303/1,341 | 1,330/1,341 |
| TUs emitting non-runtime machine code | 1,188 | 1,215 |
| eepp engine TUs passing | 485/494 | 485/494 |
| Oniguruma TUs passing | 28/51 | 51/51 |
| HarfBuzz TUs passing | 65/69 | 69/69 |

The same 1,188 selected TUs were also measured at O3 with nine workers:

| Compiler | Time |
| --- | ---: |
| FTLC 0.4.22 | 20.20 s |
| FTLC 0.4.24 | 18.17 s |
| GCC 14.2 | 193.71 s |
| Clang 19.1.7 | 175.18 s |

The GCC/Clang values are from the original experiment; FTLC 0.4.24 was measured
in a later session. They are one run each, not a controlled proof of a 10%
release-to-release speedup. GCC/Clang emit conventional native objects; FTLC
`-S` emits disassembly of real native machine code, not just metadata.

A separate Oniguruma smoke executable compiled and ran with both FTLC 0.4.24 and
GCC, returning the same regex search and capture offsets. It needed no source
patch: the direct whole-program source list excluded `mktable.c` (a standalone
generator) and `unicode_fold_data.c` (already included by `unicode.c`), and
included `sjis_prop.c` and `euc_jp_prop.c` to resolve property-name lookups.
The exact Premake archive source list is still preserved by default in the
script; a static archive and a direct whole-program source list have different
selection behavior.

## Remaining blockers and upstream tracking

Two compiler bugs were reported during the first experiment and are fixed,
independently verified with the original minimal programs in FTLC 0.4.24:

- [FTLC #35](https://github.com/rysana-os/ftlc/issues/35): C enum tag and typedef
  in separate namespaces; unlocked 23 Oniguruma TUs.
- [FTLC #36](https://github.com/rysana-os/ftlc/issues/36): C++ elaborated
  class-template specialization in a template argument; unlocked 4 HarfBuzz TUs.
- [FTLC #37](https://github.com/rysana-os/ftlc/issues/37): duplicate C++ using
  directive becomes invisible across TUs, still reproducible in 0.4.24.
  Upstream tracks the underlying parser-state isolation issue in
  [#90](https://github.com/rysana-os/ftlc/issues/90).

HarfBuzz and the combined engine continue to fail with multi-TU name lookup,
ambiguous operators and template issues. The remaining individual errors include
GLM dependent names, tSize/Vector2 conditional conversions, string/Color overload
resolution, unordered_dense and generic lambda/type deduction, and unsupported
system headers or functions (e.g. `secure_getenv`). SOIL2 GLX header availability
depends on the host header setup.

Follow upstream releases and #90. When a new release appears, run the same
pinned eepp checkout and identical flags first; then optionally test current
develop. Compare the set of failed source filenames and diagnostics rather than
just the pass count. Reproduce remaining bugs with small, standalone examples
and verify against GCC and Clang before reporting. Avoid large changes to eepp
until the compiler supports the required graphics and external binary ABI
interoperability. Do not substitute IPC or permanently stub unavailable system
functions just to make these numbers look better.
