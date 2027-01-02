#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Edi's C++ unit gate — the one doctest binary, built in core-build's tree.
#
# The crysta precedent (tools/ci/cpp-test.sh there) shards a 112-case suite off a committed
# cost table. edi's tier is ONE binary with no cost table and no derivation, so this is the
# proportionate port: configure, build the EXCLUDE_FROM_ALL target, run it once. Sharding
# arrives here if and when the case count makes it pay, not before.
#
# This is the ONE script the pixi task and any CI surface invoke, so the surfaces cannot
# diverge (the crysta _lto_correctness.sh discipline).
#
# Fails closed, and the two refusals below are the point: a C++ tier that reports success
# because it has no cases, or because doctest is missing from the env, asserts nothing.
set -euo pipefail
cd "$(dirname "$0")/../.."

# The tier runs in core-build's own tree — build/ci, or build/ci-consumer for a candidate SDK — whose
# configure is identical to the separate build/tests this used to configure. The edi_tests target is built
# there by core-build, under its producer lock; a consumer job instead restores the tree `native ·
# <platform>` built once (EDI_NATIVE_ARTIFACT=1) and configures nothing.
if [ -n "${CRYSTA_SDK_DIR:-}" ]; then TREE=build/ci-consumer; else TREE=build/ci; fi
# The integration tier's native binary is built in the same tree when it has cases, so its Python
# gates find it beside edi_tests.
targets=edi_tests
[ "$(cat "$TREE/edi_integration_tests_case_files.txt" 2>/dev/null || echo 1)" = 0 ] || targets="edi_tests edi_integration_tests"
EDI_CORE_TARGETS="$targets" bash tools/ci/core-build.sh

# The target is defined only when doctest resolves AND tests/unit/cpp/test_*.cpp is non-empty
# (core/CMakeLists.txt). Absent either, the tier cannot assert anything — refuse loudly rather
# than exit 0 on a vacuous run.
case_files=$(cat "$TREE/edi_tests_case_files.txt" 2>/dev/null || echo 0)
if [ "${case_files:-0}" -lt 1 ]; then
    echo "cpp-test: no edi_tests target — either doctest is absent from the env or the tier" >&2
    echo "has no cases (tests/unit/cpp/test_*.cpp). An empty C++ tier is a refusal, not a pass." >&2
    exit 1
fi

# Snapshot after building so this check covers outputs from both test binaries.
source_snapshot="$(mktemp "$TREE/cpp-test-source.XXXXXX")"
trap 'rm -f "$source_snapshot"' EXIT
python -m tools.testing.source_guard snapshot "$source_snapshot"

# Fault control for tools/ci/cpp-test-faults.sh only (never set in CI): no-summary drops the unit
# binary's doctest summary from its log.
FAULT="${CPP_TEST_FAULT:-}"
suffix="$(python -c 'import sys; print(".exe" if sys.platform == "win32" else "")')"
# Both tiers run whenever they were built: a failed unit case says nothing about the integration
# cases, so the script reports every tier and fails at the end.
failed=0
log="$TREE/edi_tests.log"
status=0
EDI_CPP_OUTCOMES="$TREE/edi_tests.outcomes" "$TREE/core/edi_tests$suffix" >"$log" 2>&1 || status=$?
python tools/ci/cpp_outcomes.py record "$TREE/edi_tests.outcomes" 'cpp unit' || failed=1
cat "$log"
[ "$FAULT" != no-summary ] || : >"$log"
if [ "$status" -ne 0 ] && python tools/ci/cpp_outcomes.py known "$TREE/edi_tests.outcomes" "$status"; then
    echo "cpp-test: edi_tests exited $status, every failed case a known red here"
elif [ "$status" -ne 0 ]; then
    echo "cpp-test: edi_tests exited $status" >&2
    failed=1
else
    # Non-vacuity: doctest exits 0 on "no test cases ran", so the reported count is what proves
    # the binary did work. Parsed from doctest's own summary line.
    # Guarded: a missing summary is a red result, not a reason to skip the integration tier.
    ran=$(grep -oE 'test cases: *[0-9]+' "$log" | grep -oE '[0-9]+' | head -1) || ran=''
    if [ "${ran:-0}" -lt 1 ]; then
        echo "cpp-test: edi_tests reported ${ran:-no} test cases — a green run that asserted nothing" >&2
        failed=1
    else
        echo "cpp-test: $ran C++ unit case(s) green"
    fi
fi

# The integration tier's native cases, when the tree built them.
if [ -x "$TREE/core/edi_integration_tests$suffix" ]; then
    ilog="$TREE/edi_integration_tests.log"
    istatus=0
    EDI_CPP_OUTCOMES="$TREE/edi_integration_tests.outcomes" \
        "$TREE/core/edi_integration_tests$suffix" >"$ilog" 2>&1 || istatus=$?
    python tools/ci/cpp_outcomes.py record "$TREE/edi_integration_tests.outcomes" 'cpp integration' || failed=1
    cat "$ilog"
    if [ "$istatus" -ne 0 ] && python tools/ci/cpp_outcomes.py known "$TREE/edi_integration_tests.outcomes" "$istatus"; then
        echo "cpp-test: edi_integration_tests exited $istatus, every failed case a known red here"
    elif [ "$istatus" -ne 0 ]; then
        echo "cpp-test: edi_integration_tests exited $istatus" >&2
        failed=1
    else
        echo "cpp-test: C++ integration cases green"
    fi
fi
python -m tools.testing.source_guard check "$source_snapshot" || failed=1
exit "$failed"
