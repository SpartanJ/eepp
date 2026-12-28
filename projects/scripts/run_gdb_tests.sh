#!/bin/bash
set -euo pipefail
CANONPATH=$(readlink -f "$0")
DIRPATH="$(dirname "$CANONPATH")"

cd ../../bin/unit_tests

echo "=== Running eepp unit tests under GDB (xvfb) ==="

# Process.joinRetriesInterruptedWaits sends SIGUSR1 to interrupt waitpid(), and
# Process.foregroundForwardsHangupAndBoundsAnUncooperativeChild sends SIGHUP to its handler.
# IdleSleep.terminationSignalWakesTheLoop sends SIGTERM to SDL's handler.
# Deliver them without stopping the batch debugger before the suite finishes.
sh "$DIRPATH/xvfb-run-eepp" \
  gdb --batch --quiet --return-child-result \
    -ex "set confirm off" \
    -ex "set print thread-events off" \
    -ex "handle SIGUSR1 nostop noprint pass" \
    -ex "handle SIGHUP nostop noprint pass" \
    -ex "handle SIGTERM nostop noprint pass" \
    -ex "run" \
    -ex "bt full" \
    -ex "thread apply all bt full" \
    -ex "info registers" \
    -ex "quit" \
    --args ./eepp-unit_tests "$@"

GDB_STATUS=$?

if [ $GDB_STATUS -ne 0 ] && [ $GDB_STATUS -ne 139 ]; then
  echo "❌ GDB exited with unexpected code: $GDB_STATUS"
  exit 1
fi

echo "✅ Unit tests completed (GDB status: $GDB_STATUS)"
