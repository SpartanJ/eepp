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
exit "$result"
