#!/bin/bash
# Time the compiler driver, including cache lookups and any work it does at link time.
kind=Linking
for arg in "$@"; do
	if [[ "$arg" == -c ]]; then
		kind=Compilation
		break
	fi
done
started=$EPOCHREALTIME
"$@"
result=$?
printf '%s\t%s\t%s\n' "$kind" "$started" "$EPOCHREALTIME" >> "$EEPP_COMPILER_TIMINGS"
if (( result != 0 )); then
	printf 'Compiler command failed (exit %s):' "$result" >&2
	printf ' %q' "$@" >&2
	printf '\n' >&2
fi
exit "$result"
