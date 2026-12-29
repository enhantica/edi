#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Run the app's Qt Quick Test tier against the built app runner. The desktop launcher stages
# the two native fixture sets where needed. A selected QML file keeps its normal runner arguments.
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
mkdir -p "$ROOT/build/app"
log="$ROOT/build/app/app-test.log"
# Both the ordinary tier and CI run files separately so each can receive its own fixtures.
command=(python3 tools/ci/qt_tier.py "$runner")
if [ "$#" -eq 0 ]; then
    command+=(--part "${EDI_APP_TEST_PART:-1/1}")
    if [ -n "${EDI_OUTCOMES:-}" ]; then
        exec "${command[@]}"
    fi
else
    command+=(--direct "$@")
fi
set +e
"${command[@]}" 2>&1 | tee "$log"
status=${PIPESTATUS[0]}
set -e
if [ "$status" -ne 0 ]; then
    echo "app-test: edi_app_tests exited $status" >&2
    exit "$status"
fi
if [ "$#" -ne 0 ]; then
    read -r ran skipped < <(awk '
        /^(PASS|FAIL!)[[:space:]]*:/ && !/::(initTestCase|cleanupTestCase)\(/ { ++ran }
        /^SKIP[[:space:]]*:/ { ++skipped }
        END { print ran+0, skipped+0 }
    ' "$log")
    if [ "$ran" -lt 1 ]; then
        echo "app-test: no case executed ($skipped not run)"
        exit 1
    fi
    echo "app-test: $ran app case(s) passed, $skipped not run"
fi
