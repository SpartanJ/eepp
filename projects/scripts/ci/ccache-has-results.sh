#!/bin/bash
# The job can skip writing a snapshot after a hit-only build, unless it is seeding R2.
[[ -f "$1" ]] && awk -v seed="${EEPP_R2_CCACHE_ETAG:-}" '
	$1 == "cache_miss" && $2 > 0 { changed = 1 }
	$1 == "files_in_cache" && $2 > 0 { populated = 1 }
	END { exit !(changed || (seed == "missing" && populated)) }
' "$1"
