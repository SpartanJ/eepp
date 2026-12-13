#!/bin/bash
set -euo pipefail
probe=$(mktemp -d "$RUNNER_TEMP/eepp-wasm-probe.XXXXXX")
trap 'rm -rf "$probe"' EXIT
cd "$probe"
# Keep probe hits and misses out of the eepp build's compiler statistics.
export CCACHE_DIR="$probe/cache" CCACHE_BASEDIR="$probe"
printf '#include <cstdio>\nint main() { std::puts("eepp wasm cache probe"); }\n' > probe.cpp
em++ -O3 -sUSE_SDL=2 -c probe.cpp -o probe.o
mv probe.o cold.o
em++ -O3 -sUSE_SDL=2 -c probe.cpp -o probe.o
cmp cold.o probe.o
if ! ccache --print-stats | awk '
	$1 == "direct_cache_hit" || $1 == "preprocessed_cache_hit" { hits += $2 }
	END { exit !(hits > 0) }
'; then
	echo '::warning::The Emscripten compiler cache probe had no hits.'
fi
em++ -O3 probe.o -o probe.js
node probe.js | grep -Fx 'eepp wasm cache probe'
