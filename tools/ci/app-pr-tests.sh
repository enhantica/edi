#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# A pull request's app tests of save, load, fit, undo and export (ADR-0147): the Qt Quick files of the app-user-data
# group in tests/test-groups.json, run as the nightly runs them, one file at a time.
set -euo pipefail
cd "$(dirname "$0")/../.."
outcomes="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/edi-app-pr.XXXXXX")"
trap 'rm -rf "$outcomes"' EXIT
export QT_QPA_PLATFORM=offscreen QTEST_FUNCTION_TIMEOUT="${QTEST_FUNCTION_TIMEOUT:-240000}"
EDI_OUTCOMES="$outcomes" EDI_APP_GROUP=app-user-data EDI_APP_TEST_PART=1/1 bash tools/ci/app-test.sh
