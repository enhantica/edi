#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# ADR-0020 §3: the two-thread witness. The calculation worker calculates on a snapshot while the
# owner thread uses the live project, with no global lock around crysta. This gate runs that
# scenario — the tests lane's probe — under ThreadSanitizer, with crysta and edi's core both
# instrumented, and requires that nothing is reported.
#
# The ordinary SDK is not instrumented, so a race inside crysta would go unseen. crysta comes as the
# pinned commit's `linux-64-tsan` archive, from its public release (ADR-0148) or, at a desk,
# `pixi run -e app crysta-compile linux-64-tsan`. Nothing here compiles it.
#
# Linux only: one platform witnesses the sharing, and macOS's sanitizer runtime is not in the pinned
# toolchain. OMP_NUM_THREADS=1: libgomp is not instrumented and would report its own team; the race
# under test is between the worker thread and the owner thread, not inside an OpenMP region.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$(pwd)"

if [ "$(uname -s)" != "Linux" ]; then
    echo "tsan-worker: Linux only — not run on $(uname -s)"
    exit 0
fi
PROBE=tests/unit/cpp/e04_t9_tsan_probe.cpp
if [ ! -f "$PROBE" ]; then
    echo "tsan-worker: $PROBE is missing — the gate has no scenario to run" >&2
    exit 1
fi

if [ -n "${CRYSTA_SDK_DIR:-}" ]; then
    echo "tsan-worker: it checks the pinned crysta alone; unset CRYSTA_SDK_DIR" >&2
    exit 1
fi
TREE="$ROOT/build/tsan"
mkdir -p "$TREE"
FLAGS="-fsanitize=thread -fno-omit-frame-pointer -g"
SHA="$(python tools/ci/crysta_sdk.py pins pixi.toml)"
[ -n "${CI:-}" ] || python tools/ci/crysta_archives.py desk linux-64-tsan >&2
CRYSTA="$(python tools/ci/crysta_sdk.py fetch --platform linux-64-tsan \
    --key "$(bash tools/ci/crysta-compile.sh --key linux-64-tsan)")"
echo "${CRYSTA%%$'\n'*}"  # the archive's provenance line, then its folder
PREFIX="${CRYSTA##*$'\n'}"

# edi's core, the probe and the negative control, in the same instrumented tree. CMake remembers where it found
# crysta, so its location is given on every run: a moved pin is then linked, not the crysta of the run before.
cmake -S tools/ci/tsan -B "$TREE/edi" -G Ninja --no-warn-unused-cli -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DCMAKE_PREFIX_PATH="$PREFIX" -Dcrysta_DIR="$PREFIX/lib/cmake/crysta" -DEDI_ROOT="$ROOT" \
    -DCMAKE_CXX_FLAGS="$FLAGS" -DCMAKE_EXE_LINKER_FLAGS=-fsanitize=thread >/dev/null
python tools/ci/compile_large.py "$TREE/edi"  # the largest first, for the memory
cmake --build "$TREE/edi" -j ${CMAKE_BUILD_PARALLEL_LEVEL:-}

export OMP_NUM_THREADS=1
export TSAN_OPTIONS="exitcode=66 ${TSAN_OPTIONS:-}"

# The control first: the sanitizer must report the deliberate race, or its silence means nothing.
control_status=0
"$TREE/edi/tsan_control" >"$TREE/control.log" 2>&1 || control_status=$?
if [ "$control_status" -ne 66 ] || ! grep -q "WARNING: ThreadSanitizer: data race" "$TREE/control.log"; then
    echo "tsan-worker: the negative control reported no data race (exit $control_status) — this tree" >&2
    echo "is not instrumented, so a clean probe run would prove nothing" >&2
    exit 1
fi

log="$TREE/tsan-worker.log"
status=0
"$TREE/edi/e04_t9_tsan_probe" >"$log" 2>&1 || status=$?
cat "$log"
reports=$(grep -c "WARNING: ThreadSanitizer" "$log" || true)
if [ "$status" -ne 0 ] || [ "$reports" -ne 0 ]; then
    echo "tsan-worker: the probe exited $status with $reports ThreadSanitizer report(s)" >&2
    exit 1
fi
echo "tsan-worker: no ThreadSanitizer report (crysta $SHA and edi's core, both instrumented; control reported)"
