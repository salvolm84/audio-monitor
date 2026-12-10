#!/bin/sh
# Live test of AM Relay inside REAPER (macOS). Needs the plugins installed and REAPER closed.
#   Tests/reaper/run_live_test.sh [build-dir]
# Starts a separate REAPER instance with an empty project (master muted), builds two tracks
# playing the same noise (B polarity-inverted) through AM Relay, plays 12 s, renders, quits.
# AMBusProbe acts as the monitor and checks metadata, timeline alignment and the render.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD="${1:-$HERE/../../build}"
REAPER="${REAPER:-/Applications/REAPER.app/Contents/MacOS/REAPER}"
PROBE="$BUILD/AMBusProbe_artefacts/Release/AMBusProbe"
export AM_TEST_DIR="${AM_TEST_DIR:-$(mktemp -d /tmp/am_live_test.XXXXXX)}"

"$PROBE" make-wav "$AM_TEST_DIR/noise.wav"
"$PROBE" watch 75 "Probe A" "Probe B" > "$AM_TEST_DIR/probe_out.txt" 2>&1 &
PROBE_PID=$!
"$REAPER" -newinst -nosplash "$HERE/empty.rpp" "$HERE/am_live_test.lua" > /dev/null 2>&1 &

wait $PROBE_PID || true
pkill -f "$HERE/am_live_test.lua" 2>/dev/null || true   # close the test instance if it is still up
cat "$AM_TEST_DIR/reaper_log.txt" 2>/dev/null || true
cat "$AM_TEST_DIR/probe_out.txt"
grep -q "ALL PASSED" "$AM_TEST_DIR/probe_out.txt"
