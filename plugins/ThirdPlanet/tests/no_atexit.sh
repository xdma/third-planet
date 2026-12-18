#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-3.0-only
# No destructor may be left to run at exit: the MPC (3.11) ends its process with the plugin loaded (New Project), and
# a static object's destructor registered with the C library (__cxa_atexit) then runs code of a library the MPC has
# already unloaded, or a thread's objects under the thread: a crash (seen with another plugin). So the built ARM
# libraries must not import __cxa_atexit (or atexit) at all. Third Planet's threads (the MIDI out port's, Harmony
# Link's) hold only plain pointers, atomics and statically initialised mutexes.
#   plugins/ThirdPlanet/tests/no_atexit.sh        the libraries in build/ as they are (after a build)
#   plugins/ThirdPlanet/tests/no_atexit.sh both   builds with Harmony Link (TP_LINK=1) and checks, then the default
#                                                 build and checks; build/ is left with the default build
# (from the repository root; needs an nm that reads ELF: the Xcode command line tools' llvm-nm, or llvm-nm in PATH)
set -u
cd "$(dirname "$0")/../../.." || exit 1
T=plugins/ThirdPlanet
OUT="$T/build/Shostak - VST - Third Planet/VST"
NM=/Library/Developer/CommandLineTools/usr/bin/nm
[ -x "$NM" ] || NM=$(command -v llvm-nm || command -v nm) || { echo "no nm"; exit 2; }
status=0
check() {   # label
    local f syms
    for f in "$OUT/third-planet-arm32.so" "$OUT/third-planet-arm64.so"; do
        [ -f "$f" ] || { echo "$1: no $f (build first)"; status=1; continue; }
        syms=$("$NM" -D --undefined-only "$f" 2>/dev/null) || { echo "$1: nm cannot read $f"; status=1; continue; }
        [ "$(echo "$syms" | grep -c .)" -gt 5 ] || { echo "$1: nm lists no imports of $f"; status=1; continue; }
        if echo "$syms" | grep -E '\b(__cxa_atexit|__cxa_thread_atexit|__cxa_thread_atexit_impl|atexit|at_quick_exit|on_exit)\b'; then
            echo "$1: $(basename "$f") registers a destructor to run at exit"; status=1
        else
            echo "$1: $(basename "$f") imports no __cxa_atexit"
        fi
    done
}
if [ "${1:-}" = both ]; then
    python3 deps/mpc-plugin-sdk/tools/build.py $T --no-validate --define TP_LINK=1 > /dev/null 2>&1 || { echo "the build with TP_LINK=1 failed"; exit 1; }
    check "TP_LINK=1"
    python3 deps/mpc-plugin-sdk/tools/build.py $T --no-validate > /dev/null 2>&1 || { echo "the default build failed"; exit 1; }
    check "TP_LINK=0"
else
    check "build/"
fi
[ $status -eq 0 ] && echo "NO ATEXIT PASSED" || echo "NO ATEXIT FAILED"
exit $status
