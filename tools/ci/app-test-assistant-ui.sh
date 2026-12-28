#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail

runner=${1:?Path to edi_assistant_ui_tests}
export QT_QPA_PLATFORM=offscreen
functions=$("$runner" -functions)
ordinary=()
slow_off=()
while IFS= read -r line; do
    [[ $line =~ ^[[:alnum:]_]+\(\)$ ]] || continue
    name=${line%\(\)}
    case "$name" in
        fitSequenceGoesOnPastFcjFromZero|aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine|assistantSequenceAdoptsAnAutoBackground)
            slow_off+=("$name:Show actions off") ;;
        *) ordinary+=("$name") ;;
    esac
done <<< "$functions"
if (( ${#ordinary[@]} == 0 || ${#slow_off[@]} != 3 )); then
    echo 'Could not enumerate the ordinary assistant UI cases and the three slow fit functions' >&2
    exit 1
fi

status=0
"$runner" "${ordinary[@]}" || status=1
"$runner" --companion-suites || status=1
"$runner" "${slow_off[@]}" || status=1
# The shown FCJ row took 395 s (r190). The held-term comparison took 328 s before splitting
# the rows, and shown Auto background took about 270 s (r187). Keep the ordinary watchdog.
recovery=$(mktemp -d)
trap 'rm -rf -- "$recovery"' EXIT
run_shown() {
    local name=$1 limit=$2
    mkdir "$recovery/$name" || return
    EDI_APP_DATA_DIR="$recovery/$name" QTEST_FUNCTION_TIMEOUT="$limit" "$runner" "$name:Show actions on"
}
run_shown fitSequenceGoesOnPastFcjFromZero 510000 || status=1
run_shown aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine 420000 || status=1
run_shown assistantSequenceAdoptsAnAutoBackground 390000 || status=1
exit "$status"
