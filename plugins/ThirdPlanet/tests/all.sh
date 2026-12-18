#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# Every C++ test of README.md's table, built and run twice: with Harmony Link compiled out (TP_LINK=0) and in
# (TP_LINK=1). The null tests (null_test.sh, app_null.sh, link_null.sh) and host_sim are separate.
#   plugins/ThirdPlanet/tests/all.sh [0|1]   (from the repository root; default both)
set -u
cd "$(dirname "$0")/../../.." || exit 1
T=plugins/ThirdPlanet
B=$T/build/tests
mkdir -p "$B"
BASE_SRC="$T/src/app_unit.cpp $T/src/engine_unit.cpp $T/src/power.cpp $T/src/sky.cpp $T/src/link_alsa.cpp $T/src/midi_port.cpp $T/src/progression.cpp $T/src/progression_file.cpp"
status=0
for c in ${1:-0 1}; do
    SRC=$BASE_SRC
    [ "$c" = 1 ] && SRC="$BASE_SRC $T/src/link_codec.cpp $T/src/link_capture.cpp $T/src/link_worker.cpp"   # (compiled out with TP_LINK=0: #if TP_LINK inside)
    TESTS="test_plugin test_controls test_equiv test_display test_screen test_sync test_midi_out"
    [ "$c" = 1 ] && TESTS="$TESTS test_link"   # (Harmony Link's capture: TP_LINK=1 only)
    for t in $TESTS; do
        c++ -std=c++17 -O2 -DTP_LINK=$c -I$T/src -Ideps/mpc-plugin-sdk/framework $T/tests/$t.cpp $SRC \
            -o $B/${t}_$c 2>&1 | grep -E "error" && { echo "$t (TP_LINK=$c): BUILD FAILED"; status=1; continue; }
        if $B/${t}_$c > $B/${t}_$c.log 2>&1; then
            echo "$t (TP_LINK=$c): passed"
        else
            echo "$t (TP_LINK=$c): FAILED"; grep -m 10 FAIL $B/${t}_$c.log; status=1
        fi
    done
    c++ -std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize=shift-base -fsanitize-recover=address \
        -DTP_LINK=$c -I$T/src -Ideps/mpc-plugin-sdk/framework $T/tests/test_fuzz.cpp $SRC -o $B/test_fuzz_$c 2>&1 \
        | grep -E "error" && { echo "test_fuzz (TP_LINK=$c): BUILD FAILED"; status=1; continue; }
    # (T-1723: upstream's wd_read reads one sample past its buffer; reported, not fatal, until it is decided)
    if ASAN_OPTIONS=halt_on_error=0 $B/test_fuzz_$c > $B/test_fuzz_$c.log 2>&1 && \
        [ "$(grep -c 'runtime error\|ERROR: AddressSanitizer' $B/test_fuzz_$c.log)" = "$(grep -c "wd_buf" $B/test_fuzz_$c.log)" ]; then
        echo "test_fuzz (TP_LINK=$c): passed"
    else
        echo "test_fuzz (TP_LINK=$c): FAILED"; tail -5 $B/test_fuzz_$c.log; status=1
    fi
    if [ "$c" = 0 ]; then   # MIDI out's filter, ring, guard and port against a fake sequencer: built alone, once
        t=test_midi_port     # (nothing of it depends on TP_LINK; under ASan and UBSan)
        if c++ -std=c++17 -O1 -g -pthread -fsanitize=address,undefined -fno-sanitize-recover=all -I$T/src \
            $T/tests/$t.cpp $T/src/midi_port.cpp $T/src/link_alsa.cpp $T/src/progression.cpp $T/src/progression_file.cpp -o $B/$t 2>&1 | grep -E "error"; then
            echo "$t: BUILD FAILED"; status=1
        elif $B/$t > $B/$t.log 2>&1; then
            echo "$t: passed"
        else
            echo "$t: FAILED"; grep -m 10 FAIL $B/$t.log; status=1
        fi
    fi
    if [ "$c" = 0 ]; then   # Export chords' file: the formatter, and the writer against a folder of its own (pure of
        t=test_progression   # the plugin; nothing of it depends on TP_LINK; under ASan and UBSan)
        if c++ -std=c++17 -O1 -g -pthread -fsanitize=address,undefined -fno-sanitize-recover=all -I$T/src \
            $T/tests/$t.cpp $T/src/progression.cpp $T/src/progression_file.cpp -o $B/$t 2>&1 | grep -E "error"; then
            echo "$t: BUILD FAILED"; status=1
        elif $B/$t > $B/$t.log 2>&1; then
            echo "$t: passed"
        else
            echo "$t: FAILED"; grep -m 10 FAIL $B/$t.log; status=1
        fi
    fi
    if [ "$c" = 1 ]; then   # Harmony Link's wire codec: pure, so built alone (and under ASan and UBSan)
        t=test_link_codec
        if c++ -std=c++17 -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -DTP_LINK=1 -I$T/src \
            $T/tests/$t.cpp $T/src/link_codec.cpp -o $B/$t 2>&1 | grep -E "error"; then
            echo "$t (TP_LINK=1): BUILD FAILED"; status=1
        elif $B/$t > $B/$t.log 2>&1; then
            echo "$t (TP_LINK=1): passed"
        else
            echo "$t (TP_LINK=1): FAILED"; grep -m 10 FAIL $B/$t.log; status=1
        fi
        t=test_link_worker   # Harmony Link's thread against a fake sequencer: built alone (under ASan and UBSan)
        if c++ -std=c++17 -O1 -g -pthread -fsanitize=address,undefined -fno-sanitize-recover=all -DTP_LINK=1 -I$T/src \
            $T/tests/$t.cpp $T/src/link_worker.cpp $T/src/link_alsa.cpp $T/src/link_codec.cpp -o $B/$t 2>&1 | grep -E "error"; then
            echo "$t (TP_LINK=1): BUILD FAILED"; status=1
        elif $B/$t > $B/$t.log 2>&1; then
            echo "$t (TP_LINK=1): passed"
        else
            echo "$t (TP_LINK=1): FAILED"; grep -m 10 FAIL $B/$t.log; status=1
        fi
    fi
done
[ $status -eq 0 ] && echo "ALL TESTS PASSED" || echo "TESTS FAILED"
exit $status
