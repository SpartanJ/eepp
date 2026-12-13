#!/bin/bash
set -euo pipefail

tools_dir="$RUNNER_TEMP/eepp-sccache"
binary="$tools_dir/sccache"
export SCCACHE_SERVER_UDS="$tools_dir/server.sock"
export SCCACHE_CONF="$tools_dir/config"
export SCCACHE_DIR="$tools_dir/disk"

deadline=timeout
if [[ "${RUNNER_OS:-}" == macOS ]]; then
	deadline=gtimeout
fi

install_sccache() {
	local version=0.18.0
	local platform checksum
	case "$RUNNER_OS/$RUNNER_ARCH/$(uname -m)" in
		Linux/X64/x86_64)
			platform=x86_64-unknown-linux-musl
			checksum=45f1447fbe231e3037bde351ef70677dd212216c8d62ae7ca409fecc4d6acc89 ;;
		Linux/ARM64/aarch64)
			platform=aarch64-unknown-linux-musl
			checksum=2b3284d5da3b46a47dc4229e75bb7b88ac4aa99c8d754fb7d2f84997e5a4354a ;;
		macOS/ARM64/arm64)
			platform=aarch64-apple-darwin
			checksum=308184519b646f5125289e8515b36f6ca65a13a041923994aebe702348674e8e ;;
		macOS/X64/x86_64)
			platform=x86_64-apple-darwin
			checksum=1dade83cc49eeb42337565eccd534b05982820a8e44b851bd7937467a18c7aef ;;
		*) return 1 ;;
	esac
	if [[ "$RUNNER_OS" == macOS ]] && ! command -v "$deadline" >/dev/null; then
		brew install coreutils
	fi
	command -v "$deadline" >/dev/null
	command -v jq >/dev/null
	local release="sccache-v$version-$platform"
	mkdir -p "$tools_dir"
	local archive="$tools_dir/$release.tar.gz"
	curl --fail --silent --show-error --location --max-time 60 \
		"https://github.com/mozilla/sccache/releases/download/v$version/$release.tar.gz" -o "$archive"
	if [[ "$RUNNER_OS" == macOS ]]; then
		printf '%s  %s\n' "$checksum" "$archive" | shasum -a 256 --check --status
	else
		printf '%s  %s\n' "$checksum" "$archive" | sha256sum --check --status
	fi
	tar -xzf "$archive" -C "$tools_dir" --strip-components=1 "$release/sccache"
	: > "$SCCACHE_CONF"
	"$binary" --version
	echo "installed=true" >> "$GITHUB_OUTPUT"
}

start_sccache() {
	local namespace=${1:-}
	local mode=${2:-explicit}
	if [[ -n ${R2_CACHE_CONFIG:-} ]]; then
		SCCACHE_BUCKET=$(jq -r '.[0]' <<< "$R2_CACHE_CONFIG")
		SCCACHE_ENDPOINT=$(jq -r '.[1]' <<< "$R2_CACHE_CONFIG")
		AWS_ACCESS_KEY_ID=$(jq -r '.[2]' <<< "$R2_CACHE_CONFIG")
		AWS_SECRET_ACCESS_KEY=$(jq -r '.[3]' <<< "$R2_CACHE_CONFIG")
		export SCCACHE_BUCKET SCCACHE_ENDPOINT AWS_ACCESS_KEY_ID AWS_SECRET_ACCESS_KEY
		unset R2_CACHE_CONFIG
	fi
	if [[ -z ${SCCACHE_BUCKET:-} || -z ${AWS_ACCESS_KEY_ID:-} || -z ${AWS_SECRET_ACCESS_KEY:-} ||
		! ${SCCACHE_ENDPOINT:-} =~ ^https://[0-9a-f]{32}(\.(eu|fedramp))?\.r2\.cloudflarestorage\.com/?$ ]]; then
		echo '::warning::R2 compiler cache configuration is missing or invalid. Falling back to ccache.'
		return 1
	fi
	export SCCACHE_S3_KEY_PREFIX=eepp/v1/sccache/
	if [[ ${GITHUB_REF:-} == refs/tags/eepp-* ]]; then
		export SCCACHE_S3_KEY_PREFIX=eepp/v1/releases/sccache/
	fi
	if [[ -n "$namespace" ]]; then
		if [[ ! "$namespace" =~ ^[a-z0-9][a-z0-9-]{0,47}$ ]]; then
			echo '::warning::Invalid R2 benchmark namespace. Falling back to ccache.'
			return 1
		fi
		export SCCACHE_S3_KEY_PREFIX="eepp/v1/benchmarks/$namespace/sccache/"
	fi
	export SCCACHE_REGION=auto SCCACHE_S3_USE_SSL=true SCCACHE_S3_ENABLE_VIRTUAL_HOST_STYLE=false
	export SCCACHE_IDLE_TIMEOUT=0
	unset SCCACHE_GHA_ENABLED SCCACHE_GHA_VERSION SCCACHE_MULTILEVEL_CHAIN

	# Start the daemon with credentials, then keep them out of compiler invocations.
	unset MACOS_CERTIFICATE_P12_B64 MACOS_CERTIFICATE_PASSWORD MACOS_APPLE_ID MACOS_NOTARIZATION_PASSWORD MACOS_TEAM_ID
	if ! "$deadline" 15s "$binary" --start-server >/dev/null 2>&1; then
		"$deadline" 5s "$binary" --stop-server >/dev/null 2>&1 || true
		echo '::warning::Could not start the R2 compiler cache daemon.'
		return 1
	fi
	unset AWS_ACCESS_KEY_ID AWS_SECRET_ACCESS_KEY
	if ! "$deadline" 25s bash "$0" probe >/dev/null 2>&1 ||
		! "$deadline" 5s "$binary" --zero-stats >/dev/null 2>&1; then
		"$deadline" 5s "$binary" --stop-server >/dev/null 2>&1 || true
		echo '::warning::R2 compiler cache read/write probe failed. Falling back to ccache.'
		return 1
	fi
	if [[ "$mode" == shims ]]; then
		local wrappers="$tools_dir/wrappers" compiler executable
		mkdir -p "$wrappers"
		for compiler in cc c++ gcc g++ clang clang++ aarch64-linux-gnu-gcc aarch64-linux-gnu-g++; do
			if executable=$(command -v "$compiler"); then
				printf '#!/bin/bash\nif [[ -S %q ]]; then\n  exec %q %q "$@"\nfi\nexec %q "$@"\n' \
					"$SCCACHE_SERVER_UDS" "$binary" "$executable" "$executable" > "$wrappers/$compiler"
				chmod +x "$wrappers/$compiler"
			fi
		done
		echo "$wrappers" >> "$GITHUB_PATH"
	fi
	{
		printf 'SCCACHE_SERVER_UDS=%s\n' "$SCCACHE_SERVER_UDS"
		printf 'SCCACHE_CONF=%s\n' "$SCCACHE_CONF"
		printf 'SCCACHE_DIR=%s\n' "$SCCACHE_DIR"
		printf 'EEPP_COMPILER_CACHE=%s\n' "$binary"
		printf 'EEPP_COMPILER_CACHE_BACKEND=sccache-r2\n'
	} >> "$GITHUB_ENV"
	echo 'ready=true' >> "$GITHUB_OUTPUT"
}

probe_sccache() {
	# Vary the input to require a real write, then read the resulting object.
	printf 'const char eepp_cache_probe[] = "%s";\n' "$(od -An -N16 -tx1 /dev/urandom | tr -d ' \n')" > "$tools_dir/probe.c"
	"$binary" cc -c "$tools_dir/probe.c" -o "$tools_dir/probe.o"
	until "$binary" --show-stats --stats-format json | jq -e '.stats.cache_writes == 1' >/dev/null; do
		sleep 1
	done
	rm -f "$tools_dir/probe.o"
	"$binary" cc -c "$tools_dir/probe.c" -o "$tools_dir/probe.o"
	"$binary" --show-stats --stats-format json | jq -e '
		(.cache_location | startswith("s3,")) and ([.stats.cache_hits.counts[]] | add == 1)
	' >/dev/null
}

report_sccache() {
	mkdir -p .ci-metrics
	# A restarted daemon can fall back to disk. Preserve that evidence and flag it in the job.
	if [[ -S "$SCCACHE_SERVER_UDS" ]] &&
		"$deadline" 5s "$binary" --show-stats --stats-format json > .ci-metrics/sccache.json &&
		"$deadline" 5s "$binary" --stop-server > .ci-metrics/sccache.txt; then
		if ! jq -e '.cache_location | startswith("s3,")' .ci-metrics/sccache.json >/dev/null; then
			echo '::warning::The compiler cache daemon stopped using R2 during the build.'
		elif jq -e '.stats | .cache_read_errors + .cache_write_errors + .cache_timeouts > 0' .ci-metrics/sccache.json >/dev/null; then
			echo '::warning::R2 compiler cache reported errors or timeouts. See the build metrics.'
		fi
		if jq -e '.stats | .compile_requests >= 20
			and (.requests_not_cacheable + .requests_unsupported_compiler + .non_cacheable_compilations >= 20)
			and (([.cache_hits.counts[], .cache_misses.counts[]] | add // 0) == 0)' .ci-metrics/sccache.json >/dev/null; then
			echo '::warning::sccache had at least 20 requests and no cacheable compilations.'
		fi
	else
		echo '::warning::Could not collect R2 compiler cache statistics.'
	fi
}

case "${1:-}" in
	install) install_sccache ;;
	start) start_sccache "${2:-}" "${3:-explicit}" ;;
	probe) probe_sccache ;;
	report) report_sccache ;;
	*) echo 'Usage: r2-sccache.sh {install|start [benchmark-namespace]|report}' >&2; exit 2 ;;
esac
