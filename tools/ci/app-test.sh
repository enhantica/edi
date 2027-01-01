#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Run the app's Qt Quick Test tier (tests/unit/app, the tests lane's cases) with the runner `app-build`
# built. The native runner uses a local collection made from fixed project fixtures.
# Arguments go to the runner (-input, -o, a test function name). Refuses a missing runner, and a
# vacuous run: no case files, or a run that executed no case.
set -euo pipefail
cd "$(dirname "$0")/../.."
ROOT="$(pwd)"
runner="${EDI_APP_TEST_RUNNER:-build/app/app/edi_app_tests}"
if [ ! -x "$runner" ]; then
    echo "app-test: $runner is not built - run 'pixi run -e app app-build' first" >&2
    exit 1
fi
if ! compgen -G "tests/unit/app/tst_*.qml" > /dev/null; then
    echo "app-test: no tests/unit/app/tst_*.qml - a green run would assert nothing" >&2
    exit 1
fi
if [ -z "${EDI_ONLINE_SOURCES:-}" ]; then
    collection="$ROOT/build/app/fixed-collection"
    bash tools/dev/tree-collection.sh "$collection" --fixed
    url="$(python -c 'from pathlib import Path; import sys; print(Path(sys.argv[1]).as_uri())' "$collection")"
    export EDI_ONLINE_SOURCES="cod=$url;easydiffraction=$url"
fi
mkdir -p "$ROOT/build/app"
log="$ROOT/build/app/app-test.log"
# CI runs the tier one file at a time, in parts, and keeps each function's outcome (tools/ci/qt_tier.py).
if [ "$#" -eq 0 ] && [ -n "${EDI_OUTCOMES:-}" ]; then
    exec python3 tools/ci/qt_tier.py "$runner" --part "${EDI_APP_TEST_PART:-1/1}"
fi
set +e
"$runner" "$@" 2>&1 | tee "$log"
status=${PIPESTATUS[0]}
set -e
# Non-vacuity from Qt Test's own summary lines ("Totals: P passed, F failed, S skipped, ...").
ran=$(grep -oE '^Totals: [0-9]+ passed, [0-9]+ failed' "$log" | awk '{n += $2 + $4} END {print n + 0}')
if [ "$ran" -lt 1 ]; then
    echo "app-test: the runner executed no case - a green run that asserted nothing" >&2
    exit 1
fi
if [ "$status" -ne 0 ]; then
    echo "app-test: edi_app_tests exited $status" >&2
    exit "$status"
fi
echo "app-test: $ran app case(s) green"
