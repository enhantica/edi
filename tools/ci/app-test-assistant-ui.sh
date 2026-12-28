#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail

runner=${1:?Path to edi_assistant_ui_tests}
mode=${EDI_ASSISTANT_UI_CASES:-all}
case "$mode" in
    all|ordinary|shown) ;;
    *) echo "Unknown assistant UI case group: $mode" >&2; exit 2 ;;
esac
export QT_QPA_PLATFORM=offscreen
# With a file named, the output goes there too, line by line: a run that is cut keeps what it had.
if [[ -n ${EDI_ASSISTANT_UI_LOG:-} ]]; then
    mkdir -p "$(dirname "$EDI_ASSISTANT_UI_LOG")"
    exec > >(tee -i "$EDI_ASSISTANT_UI_LOG") 2>&1
fi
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
if [[ $mode != shown ]]; then
    "$runner" "${ordinary[@]}" || status=1
    "$runner" --companion-suites || status=1
    "$runner" "${slow_off[@]}" || status=1
fi
# The shown FCJ row took 395 s (r190). The held-term comparison took 328 s before splitting
# the rows, and shown Auto background took about 270 s (r187). Keep the ordinary watchdog.
if [[ $mode != ordinary ]]; then
    QTEST_FUNCTION_TIMEOUT=510000 "$runner" 'fitSequenceGoesOnPastFcjFromZero:Show actions on' || status=1
    QTEST_FUNCTION_TIMEOUT=420000 "$runner" 'aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine:Show actions on' || status=1
    QTEST_FUNCTION_TIMEOUT=390000 "$runner" 'assistantSequenceAdoptsAnAutoBackground:Show actions on' || status=1
fi
exit "$status"
