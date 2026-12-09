# CI compiler cache

## Linux R2 pilot

The Linux workflow uses sccache 0.18.0 with its S3 backend for opt-in manual runs on the protected `develop` branch of `SpartanJ/eepp`. Normal pushes still produce the nightly and stable SDKs through the existing ccache path. Pull requests use the existing ccache setup and can restore GitHub cache entries according to GitHub's ref rules. Manual pilot runs build and package the SDK and run the usual tests. GitHub Release publishing, SDK artifact uploads and GitHub compiler-cache saves run only on the existing event paths.

The setup script verifies the Linux x86-64 release archive against its pinned SHA-256. It starts the daemon with the R2 credentials in one workflow step and verifies a compiler result can be written and read. The subsequent build step uses the daemon socket and the same Premake-generated GCC/G++ commands, including the existing release debug information. The build and tests receive no R2 credentials in their step environment. A missing configuration, failed installation or failed startup probe falls back to the existing GitHub ccache restore with a warning. Compilation failures propagate as usual. The daemon reports hits, misses, errors, timeouts and non-cacheable reasons before the tests run. The `linux-pilot-metrics` artifact includes these counters in `sccache.json` and `sccache.txt`, or the ccache report, plus `.ci-metrics/timings.tsv`.

### Owner configuration

- Keep the R2 bucket private and use Standard storage. Confirm the name and account S3 endpoint in the dashboard. Put the exact bucket name in repository variable `R2_BUCKET` and the HTTPS account endpoint in `R2_ENDPOINT`. The endpoint should have no bucket path.
- Keep `R2_ACCESS_KEY_ID` and `R2_SECRET_ACCESS_KEY` scoped to Object Read & Write for this bucket. Maintain protection on `develop` and restrict who can modify trusted workflows. A GitHub environment with branch restrictions is an additional option if the credentials move there. [R2 authentication](https://developers.cloudflare.com/r2/api/tokens/), [GitHub Actions secure use](https://docs.github.com/en/actions/reference/security/secure-use)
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

## Baseline

The December 8, 2026 repository audit returned 32 active entries and 12.29 GB from both the cache list and the usage API. Thirty `ccache-v2` snapshots accounted for 11.24 GB. A FreeBSD VM image used 1.01 GB and MSYS2 packages used 44 MB. The largest entries were the Windows x86-64 MSVC SDK at 1.98 GB, the separate Windows x86-64 MSVC nightly at 1.11 GB and the FreeBSD SDK compiler cache at 1.05 GB. The two Linux GCC SDK snapshots used 841 MB and 740 MB. The list had no duplicate exact keys. Several platform variants had multiple run generations, so this snapshot measures overlapping retention. Estimating eviction frequency requires time-series data. No live cache entries were deleted.

The shared GitHub cache action stores `$RUNNER_TEMP/eepp-ccache` on native Unix runners, a native temp directory on Windows and `.ci-cache/ccache` for guests. Each key has the form `ccache-v2-<variant>--<run_id>-<run_attempt>`, and restores search the same variant prefix. Successful default-branch producers with misses save their own generation. The existing pruning logic keeps the newest confirmed generation. The Emscripten system cache uses `emscripten-<version>-<runner.os>`. Linux builds SDL3 from source before configuring the eepp compiler cache.

Historical Linux x86-64 SDK jobs used `ubuntu-24.04`, Premake5 gmake, SDL3 and `release_x86_64` with debug symbols. The latest sample used runner image `20261129.29.1` and reported GCC 13.3 for SDL. Each sample reported 2,191 cacheable calls and 63 uncacheable calls. These runs used different commits and establish the variation in the prior setup.

| Run | Dependencies | Cache setup | Build | Hits / misses | Save step | Job |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| [48197799093](https://github.com/SpartanJ/eepp/actions/runs/48197799093) | 95 s | 9 s | 381 s | 2,098 / 93 | 5 s | 14:52 |
| [48151694171](https://github.com/SpartanJ/eepp/actions/runs/48151694171) | 109 s | 11 s | 530 s | 2,063 / 128 | 6 s | 17:58 |
| [48113976101](https://github.com/SpartanJ/eepp/actions/runs/48113976101) | 265 s | 14 s | 503 s | 2,071 / 120 | 6 s | 22:02 |
| [48183108860](https://github.com/SpartanJ/eepp/actions/runs/48183108860) | 135 s | 4 s | 1,856 s | 65 / 2,126 | 6 s | 40:27 |

Unit and application packaging tests passed in all four jobs. In a local smoke test, the pinned sccache compiled the Premake `chipmunk-static` and `pugixml-static` targets with GCC/G++ 13 and a TLS loopback S3 fixture. A clean cold build took 4.21 s with 30 misses and writes. A clean build with a fresh daemon took 0.40 s with 30 remote hits and zero cache errors. The cached C++ object retained `.debug_info`. Changes to a source file, a header, the compiler and compiler flags caused misses in a separate compile check. The wrapper compiled successfully when the fixture refused storage requests mid-build. Missing credentials and an unavailable endpoint at startup selected the fallback, which compiled via ccache. Hosted CI timing, live bucket object creation and request counts are still pending.

## Remaining compiler-cache paths

| Workflow | Current compiler path and rollout dependency |
| --- | --- |
| Linux build check | GitHub ccache for pushes, PRs, disabled pilot runs and failed R2 setup. Enable broader coverage after the manual measurements and review the SDK publication boundary first. |
| macOS build check | Native ccache shims via the Premake build script. Verify Apple Clang, `xcrun` SDK and deployment target on both architectures before enabling R2. |
| Windows build check | The PowerShell setup places ccache behind MSBuild `CLToolPath`, selects embedded object debug information and retains linker PDBs. Validate a supported MSVC launcher and symbol output before switching. |
| MinGW nightly | SDK jobs explicitly wrap distinct GCC and Clang toolchains and set the target-specific compiler and binutils. Validate all three variants and the downstream Windows SDK checks before release use. |
| Android build check | Gradle `externalNativeBuild` uses NDK r29 `ndk-build` and `NDK_CCACHE`. Check actual Clang invocations and arm64 ABI output. |
| Emscripten build check | `emmake` uses `EM_COMPILER_WRAPPER`. The separate emsdk system-library cache remains on GitHub. Verify WASM compilation and linking with the pinned emsdk. |
| iOS build check | The Premake makefile receives iPhoneOS Clang and Clang++ explicitly. CMake handles the dependency build. Validate each launcher separately. |
| FreeBSD and Haiku checks | ccache runs inside guests, reports metrics via the workspace and saves through the host. Revisit after a supported binary and a guest networking or host-transfer path are verified. |
| ecode nightly | Keep the Linux/AppImage, cross-ARM64, MinGW, native macOS and Windows, FreeBSD and Haiku paths through the release rollout. The AnyLinux packaging job consumes a built artifact and runs compatibility checks in containers. Confirm signing, packaging and publishing separately before changing nightly producers. |

The Linux pilot leaves dependency caches and all release producers on their original paths. The cache inventory supports migrating compiler results first. Revisit an R2 archive backend only if dependency or guest caches account for material pressure after rollout. Keep old compiler keys available for rollback and remove confirmed obsolete key IDs only after owner approval.

## Cost and rollback

R2 Standard includes 10 GB-month of storage, 1 million Class A requests and 10 million Class B requests per month. Model a 100-build month at about 2,200 eligible results per build as roughly 220,000 reads and up to 220,000 writes, plus startup probes, retries or other requests. This stays within the request allowance if other workloads leave it available. Actual charges depend on account-wide R2 usage and whole-unit rounding. A Class A overage unit costs $4.50 and a Class B unit costs $0.36. With the full storage allowance available, 30 and 50 GB-month cost $0.30 and $0.60 at $0.015/GB-month, or $0.37 and $0.74 at $0.0185/GB-month. The higher storage rate takes effect on January 1, 2027 for new pay-as-you-go subscriptions and March 15, 2027 for existing ones. Measure the pilot against the initial $1/month budget. [Cloudflare R2 pricing](https://developers.cloudflare.com/r2/pricing/)

Disable `CI_R2_CACHE_ENABLED` to stop remote reads and writes from new runs. For a suspected compromise, disable the flag, cancel active pilot runs, rotate the bucket-scoped credentials, rebuild cleanly and select a fresh cache prefix after investigating. Monitor account usage before expanding the rollout.
