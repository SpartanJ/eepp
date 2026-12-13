# CI compiler cache

## CI rollout

With `CI_R2_CACHE_ENABLED=true`, compiler jobs in `SpartanJ/eepp` use R2 on protected `develop` pushes and manual runs, and on pushes to protected `eepp-*` release tags. Pull requests and other refs use the existing GitHub ccache path. Nightly SDK and editor jobs use the `develop` cache. Stable tags use separate release cache keys. Manual Linux runs retain the `use_r2_cache` switch for benchmarking and use the normal test and SDK packaging steps. The existing publication triggers still apply.

Linux, macOS, MinGW, Android and iOS use sccache 0.18.0 with its S3 backend. CI verifies each release archive against its pinned SHA-256, gives credentials to the cache setup step and stops the daemon after the build. Emscripten, Windows MSVC, FreeBSD and Haiku use ccache archives on R2. GitHub Actions cache handles untrusted refs and jobs where R2 is unavailable. CI emits a warning if a configured R2 backend fails to start or restore. The `linux-pilot-metrics` artifact contains the manual Linux timing and cache reports.

R2 archives use one snapshot per variant and trust group under `eepp/v1/archives/ccache-v2/`. CI validates the checksum and extracts regular cache files within a staging directory. Successful builds save snapshots when they compile new objects or seed an empty R2 key from a populated GitHub cache. Each write checks the ETag of the object the job restored, so overlapping builds can safely skip a save if another job already updated the archive. ccache compresses the compiler results. The R2 client packages them in a plain tar and bounds it to the R2 single-upload limit of 5 GiB minus 5 MiB. [R2 limits](https://developers.cloudflare.com/r2/platform/limits/)

Emscripten 4.0.1 supplies `-Xclang -iwithsysroot/include/compat` and, when SDL is disabled, `-Xclang -iwithsysroot/include/fakesdl`. Both sccache 0.18.0 and 0.21.0 reject these Clang frontend options. CI uses `EM_COMPILER_WRAPPER=ccache` and runs a separate compile-twice and Node execution probe. The SDK and its generated system libraries keep the versioned `setup-emsdk` cache, which restored a 420 MiB archive in the reference job. [Emscripten driver](https://github.com/emscripten-core/emscripten/blob/4.0.1/emcc.py), [sccache 0.21.0 Clang argument parser](https://github.com/mozilla/sccache/blob/v0.21.0/src/compiler/clang.rs), [SDK caching](https://github.com/emscripten-core/setup-emsdk#cache)

The Emscripten job pins ccache 4.14.4 and includes that version in its cache key. Ubuntu 24.04's ccache 4.9.1 reports a cache error when a HarfBuzz `#line` directive names a generated input absent from the checkout. That counter reproduced locally with a successful compiler fallback. The hosted job reported the counter before Make failed without a compiler diagnostic in the job log. Future failures upload the full build output and compiler timings. On the failing revision, `eepp-emscripten-build` passed with the pinned compiler cache. A clean rebuild reused 1,968 of 2,058 requests, and the generated WebAssembly passed three focused Chromium tests. [Hosted failure](https://github.com/SpartanJ/eepp/actions/runs/49168603626/job/151253864265), [ccache release notes](https://ccache.dev/releasenotes.html)

Haiku uses the VM action's SSH connection with workspace sync disabled. The Linux runner sends tracked sources and submodule contents as a gzip archive and sends the ccache directory as a plain tar. The guest extracts both on BFS and reconfigures SDL3 with ccache enabled. The host streams the build log during the build, fetches the package and metrics after the build, and retrieves compiler results only when a successful build can publish new cache contents. The release and compiler cache credentials stay on the runner. [Haiku VM action](https://github.com/vmactions/haiku-vm#2-share-code)

### Owner configuration

- Keep the R2 bucket private and use Standard storage. Confirm the name and account S3 endpoint in the dashboard. Put the exact bucket name in repository variable `R2_BUCKET` and the HTTPS account endpoint in `R2_ENDPOINT`. The endpoint should have no bucket path.
- Keep `R2_ACCESS_KEY_ID` and `R2_SECRET_ACCESS_KEY` scoped to Object Read & Write for this bucket. Maintain protection on `develop` and protect `eepp-*` tags to enable R2 on stable releases. A GitHub environment with ref restrictions is an additional option if the credentials move there. [R2 authentication](https://developers.cloudflare.com/r2/api/tokens/), [GitHub Actions secure use](https://docs.github.com/en/actions/reference/security/secure-use)
- Apply 60-day object expiration to `eepp/v1/` and retain the incomplete multipart upload cleanup rule. The rule expires objects based on creation age. Use the dashboard to track stored bytes and operations weekly during rollout and monthly afterwards. [R2 object lifecycles](https://developers.cloudflare.com/r2/buckets/object-lifecycles/)
- Set `CI_R2_CACHE_ENABLED` to `true` when the dashboard and repository configuration are ready. Unset it or set it to `false` to restore ccache on every run. The GitHub API listed none of the three repository variables during the baseline audit. It reported `develop` as protected.

[Pinned sccache release](https://github.com/mozilla/sccache/releases/tag/v0.18.0), [S3 and R2 options](https://github.com/mozilla/sccache/blob/v0.18.0/docs/S3.md)

### Benchmark procedure

Dispatch the **Linux** workflow on `develop`. Set `use_r2_cache=false` for a ccache baseline. For a cold R2 sample, set `use_r2_cache=true` and choose a new `benchmark_namespace` such as `linux-20261208-a`. Reuse that namespace on a fresh runner for the warm sample. The setup writes a small probe object on each R2 run and resets the counters before the build. An empty namespace uses `eepp/v1/sccache/`. Named benchmarks use `eepp/v1/benchmarks/<namespace>/sccache/` and expire under the same lifecycle rule.

```sh
gh workflow run eepp-linux-build-check.yml --ref develop -f use_r2_cache=false
gh workflow run eepp-linux-build-check.yml --ref develop -f use_r2_cache=true -f benchmark_namespace=linux-20261208-a
```

Collect three comparable baseline and cold/warm pairs on the same commit and runner image. Use a fresh namespace for each cold run. Log the compiler, SDL version, runner image, cache setup and restore time, compilation time, test status and full job duration. Compare the two manual configurations for full job time because normal pushes have additional artifact and publication steps. Inspect the R2 object prefix and operation counts in Cloudflare and use the CI artifact to verify hits on a fresh runner. Repeat on a small source change and check invalidation for headers, compiler, SDK and flags, as well as debug information. Confirm the fork PR and same-repository PR paths still use ccache with the flag enabled. The rollout target is at least 80% hits on eligible identical invocations, comparable or better full job time and passing tests.

Emscripten, Haiku SDK, and Windows MSVC SDK dispatches also accept `benchmark_namespace`. Use a new namespace on a trusted protected ref for the cold run and the same namespace and commit for the warm run. Use that namespace once more after the selected source change. Benchmark builds use `eepp/v1/benchmarks/<namespace>/archives/`, bypass production cache seeding, and skip publishing SDK releases. Check the archive download and upload bytes and durations in the Actions summary and the final job duration in Actions. GitHub fallback continues to use the production size limits during ordinary runs.

Compiler-driver phase timings include cache lookup and linker driver work. A phase's cumulative time adds individual commands. Its wall time counts intervals when at least one command of that phase ran. The compilation and linking wall times can overlap. MSBuild reports cumulative CL and Link task timings in its performance summary. The job duration in Actions also includes the runner's setup and cleanup.

## Baseline

The December 8, 2026 repository audit returned 32 active entries and 12.29 GB from both the cache list and the usage API. Thirty `ccache-v2` snapshots accounted for 11.24 GB. A FreeBSD VM image used 1.01 GB and MSYS2 packages used 44 MB. The largest entries were the Windows x86-64 MSVC SDK at 1.98 GB, the separate Windows x86-64 MSVC nightly at 1.11 GB and the FreeBSD SDK compiler cache at 1.05 GB. The two Linux GCC SDK snapshots used 841 MB and 740 MB. The list had no duplicate exact keys. Several platform variants had multiple run generations, so this snapshot measures overlapping retention. Estimating eviction frequency requires time-series data. No live cache entries were deleted.

The shared GitHub cache action stores `$RUNNER_TEMP/eepp-ccache` on native Unix runners, a native temp directory on Windows and `.ci-cache/ccache` for guests. Each key has the form `ccache-v2-<variant>--<run_id>-<run_attempt>`, and restores search the same variant prefix. Successful default-branch producers with misses save their own generation. The prune step keeps the newest confirmed generation. The Emscripten system cache uses `emscripten-<version>-<runner.os>`. Linux builds SDL3 from source before configuring the eepp compiler cache.

### Archive size trials

| Variant | Prior limit | R2 trial | GitHub fallback | Baseline evidence |
| --- | ---: | ---: | ---: | --- |
| Emscripten | 300 MB | 600 MB | 300 MB | The first hosted run with the restored cache reported 99.83% capacity and 75 cleanups |
| Windows MSVC SDK | 2 GB | 5 GB | 2 GB | 99.65% full and 113 cleanups |
| Haiku SDK | 1 GB | 2 GB | 1 GB | 100.7% full and 74 cleanups |
| FreeBSD SDK | 1.5 GB | 2.5 GB | 1.5 GB | 99.82% full and 115 cleanups |
| Haiku ecode nightly | 250 MB | 500 MB | 250 MB | 99.94% full and 11 cleanups |
| Windows MSVC ecode nightlies | 1.1 GB each | 2.5 GB each | 1.1 GB each | x86-64 and ARM64 reported 125 and 138 cleanups |

These limits use decimal ccache units. The R2 keys keep SDK and nightly variants and release and development snapshots distinct. The observed workloads justify trial headroom. Compare cleanup frequency, archive size, restore duration and save duration over several normal development builds before increasing limits again. [Windows reference](https://github.com/SpartanJ/eepp/actions/runs/49134117708/job/151143814744), [Haiku reference](https://github.com/SpartanJ/eepp/actions/runs/49134117704/job/151143814786), [FreeBSD sample](https://github.com/SpartanJ/eepp/actions/runs/49157504920), [Nightly sample](https://github.com/SpartanJ/eepp/actions/runs/49149595041)

The Windows SDK reference job took 43m 43s including 33m 38s of build time, 41s to restore the R2 archive and 1m 45s to save it. The 5 GB trial should be compared with those transfer times as well as the 84.77% hit rate. [Windows reference](https://github.com/SpartanJ/eepp/actions/runs/49134117708/job/151143814744)

The December 13 workflow sample confirmed R2 hit rates of 86.30% for Android, 95.67% for Linux, 81.19% for macOS, 89.86% for iOS and 78.39–83.82% for the MinGW SDK variants. Native sccache shares its R2 prefix across compatible invocations. Linux and macOS build SDL3 before setting up the eepp compiler cache, so future job comparisons should measure SDL3 and linking separately. [Android run](https://github.com/SpartanJ/eepp/actions/runs/49157504982), [Linux run](https://github.com/SpartanJ/eepp/actions/runs/49149595092), [macOS run](https://github.com/SpartanJ/eepp/actions/runs/49157504877), [iOS run](https://github.com/SpartanJ/eepp/actions/runs/49157504981), [MinGW SDK run](https://github.com/SpartanJ/eepp/actions/runs/49157504878)

The FreeBSD SDK spent about two minutes in workspace transfer, and the FreeBSD nightly hit 98.26% with its 250 MB cache. Retest FreeBSD transfer if the larger SDK archive materially increases it. [FreeBSD SDK sample](https://github.com/SpartanJ/eepp/actions/runs/49157504920), [Nightly sample](https://github.com/SpartanJ/eepp/actions/runs/49149595041)

Historical Linux x86-64 SDK jobs used `ubuntu-24.04`, Premake5 gmake, SDL3 and `release_x86_64` with debug symbols. The latest sample used runner image `20261129.29.1` and reported GCC 13.3 for SDL. Each sample reported 2,191 cacheable calls and 63 uncacheable calls. These runs used different commits and establish the variation in the prior setup.

| Run | Dependencies | Cache setup | Build | Hits / misses | Save step | Job |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [48197799093](https://github.com/SpartanJ/eepp/actions/runs/48197799093) | 95 s | 9 s | 381 s | 2,098 / 93 | 5 s | 14:52 |
| [48151694171](https://github.com/SpartanJ/eepp/actions/runs/48151694171) | 109 s | 11 s | 530 s | 2,063 / 128 | 6 s | 17:58 |
| [48113976101](https://github.com/SpartanJ/eepp/actions/runs/48113976101) | 265 s | 14 s | 503 s | 2,071 / 120 | 6 s | 22:02 |
| [48183108860](https://github.com/SpartanJ/eepp/actions/runs/48183108860) | 135 s | 4 s | 1,856 s | 65 / 2,126 | 6 s | 40:27 |

Unit and application packaging tests passed in all four jobs. The manual Linux pilot on commit `e236efa2a` took 42m 35s with a cold R2 cache and 8m 33s with a warm R2 cache. The warm run hit 95.76% of eligible compilations with zero R2 errors. Warm ccache on the same commit took 6m 07s. [Cold R2](https://github.com/SpartanJ/eepp/actions/runs/48216421546), [Warm R2](https://github.com/SpartanJ/eepp/actions/runs/48224439277), [Warm ccache](https://github.com/SpartanJ/eepp/actions/runs/48213887135)

Dependency caches remain on GitHub. Keep old compiler keys available for rollback and remove confirmed obsolete key IDs only after owner approval.

## December 13 local validation

The Emscripten builds used revision `cd845c7ae`, SDK 4.0.1 and up to 12 make jobs on a Ryzen 9 9950X. The runner also ran the Haiku and validation jobs during some samples. The timings describe those runs and are separate from the GitHub-hosted reference build of 46m 30s, which rejected all 2,108 compilations. [Emscripten reference job](https://github.com/SpartanJ/eepp/actions/runs/49134117743/job/151143814699)

| Configuration | Build | Hits | Misses | Uncacheable | Cleanups |
| --- | ---: | ---: | ---: | ---: | ---: |
| Original sccache 0.18.0, system cache warm | 8m 49s | 0 | 0 | 2,058 | 0 |
| ccache, empty compiler cache | 5m 20s | 67 | 2,109 | 0 | 0 |
| ccache, clean rebuild of the same revision | 3m 07s | 1,968 (95.63%) | 90 | 0 | 0 |
| ccache, clean rebuild after editing `uicodeeditor.hpp` | 5m 57s | 1,911 (92.86%) | 147 | 0 | 0 |

The cold run included additional system-library compiler calls. In the warm build, compilation occupied 165 wall seconds and linking occupied 175 wall seconds, with overlap. The warm build and original sccache build both passed three focused Chromium unit tests, and all 48 Wasm modules retained the same imports and exports. Build-time strings cause some object and binary contents to vary across clean builds.

The Emscripten archive tests round-tripped a 103 MB compiler snapshot with 4,516 members through a local S3 test double, rejected a corrupt checksum and handled a competing save. Two `act` runs exercised GitHub fallback on Ubuntu 24.04. The second run restored the first run's cache. Live R2 transfers with the new workflow and long-run eviction and capacity measurements still require targeted GitHub-hosted runs.

The hosted Haiku reference spent 12m 34s uploading the workspace and 16m 58s copying back about 3.1 GiB. The local `act` benchmark used a 12-vCPU KVM guest. The source gzip level test produced 49.7 MB in 1.78s at level 1 and 43.8 MB in 6.81s at level 6. The local cold compile finished in 26m 22s with a 646 MB compiler archive, which returned to the host in 7.32s. The test fixture supplied an invalid SDK version on that first run, so its output transfer covered compiler results and diagnostics. An independent forced failure confirmed that the host retained the guest exit status, log and partial timings. [Haiku reference job](https://github.com/SpartanJ/eepp/actions/runs/49134117704/job/151143814786)

The fresh local VM received the 49 MB source archive in 0.54s and the 646 MB cache in 5.49s. It extracted the cache on BFS in 0.49s. Its test harness also measured an 8.03s return of a 726 MB compiler archive. The warm build recorded 1,861 hits from 2,099 eligible calls (88.66%) before a compiler failure. The header matched the host SHA-256 and the failed translation unit compiled successfully when retried on the same guest. A complete warm Haiku build remains unverified. SDL3 configure, build and install took 71s on the cold VM and 140s on the warm VM. CMake feature probes and SDL3 precompiled-header invocations still incur work. Profile that stage and its package inputs before considering a prepared VM image.

A separate native run packaged the reference SDK binaries against the current workspace. All expected tools and libraries passed the package smoke checks, including launching the packaged editor. The 66 MB results archive returned in 0.57s and the SDK uploaded successfully to the local Actions artifact service. The nightly-format ecode package also launched successfully when built from the cold run's binaries. Hosted upload and download times and nightly release publishing still need verification with the changed workflow.

## Cost and rollback

R2 Standard includes 10 GB-month of storage, 1 million Class A requests and 10 million Class B requests per month. For native sccache, model a 100-build month at about 2,200 eligible results per build as roughly 220,000 reads and up to 220,000 writes, plus startup probes, retries or other requests. Archive-backed jobs use one read per restore and at most one write per save. Sum the stored archive sizes by variant and trust group when checking the storage footprint. Actual charges depend on account-wide R2 usage and whole-unit rounding. A Class A overage unit costs $4.50 and a Class B unit costs $0.36. With the full storage allowance available, 30 and 50 GB-month cost $0.30 and $0.60 at $0.015/GB-month, or $0.37 and $0.74 at $0.0185/GB-month. The higher storage rate takes effect on January 1, 2027 for new pay-as-you-go subscriptions and March 15, 2027 for existing ones. Measure the pilot against the initial $1/month budget. [Cloudflare R2 pricing](https://developers.cloudflare.com/r2/pricing/)

Disable `CI_R2_CACHE_ENABLED` to stop remote reads and writes from new runs. For a suspected compromise, disable the flag, cancel active pilot runs, rotate the bucket-scoped credentials, rebuild cleanly and select a fresh cache prefix after investigating. Monitor account usage before expanding the rollout.
