#!/bin/bash
# Measure a command without hiding a failed compiler or packager exit status.
set -u
metrics_dir="$(cd "$(dirname "$0")/../../.." && pwd)/.ci-metrics"
mkdir -p "$metrics_dir"
if [[ $1 == --record ]]; then
	printf '%s\t%s\t%s\n' "$2" "$(( $(date +%s) - $3 ))" "$4" >> "$metrics_dir/timings.tsv"
	exit 0
fi
label=$1
shift
started=${EPOCHREALTIME:-$(date +%s)}
"$@"
result=$?
finished=${EPOCHREALTIME:-$(date +%s)}
elapsed=$(LC_ALL=C awk -v start="$started" -v end="$finished" 'BEGIN { printf "%.2f", end - start }')
printf '%s\t%s\t%s\n' "$label" "$elapsed" "$result" >> "$metrics_dir/timings.tsv"
echo "$label: ${elapsed}s (exit $result)" >&2
exit "$result"
