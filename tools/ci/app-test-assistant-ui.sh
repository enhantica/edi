#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail

runner=${1:?Path to edi_assistant_ui_tests}
mode=${EDI_ASSISTANT_UI_CASES:-all}
case "$mode" in
    all|ordinary|shown|sequence) ;;
    *) echo "Unknown assistant UI case group: $mode" >&2; exit 2 ;;
esac
export QT_QPA_PLATFORM=offscreen
functions=$("$runner" -functions)
ordinary=()
slow_off=()
shown=()
sequence=()
while IFS= read -r line; do
    [[ $line =~ ^[[:alnum:]_]+\(\)$ ]] || continue
    name=${line%\(\)}
    case "$name" in
        fitSequenceGoesOnPastFcjFromZero|aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine|assistantSequenceAdoptsAnAutoBackground)
            slow_off+=("$name:Show actions off") ;;
        # These take most of the time; at night Linux gives them parts of their own (ci-shards.json).
        shownFitArbitratesDeliveredUserInput) shown+=("$name") ;;
        visibleFitSequence*|everyAssistantFitIsAClick|linkedScanNotFetchedIsFittedAlikeShownOrNot|optionalTermsStartAtZeroWhenShown)
            sequence+=("$name") ;;
        *) ordinary+=("$name") ;;
    esac
done <<< "$functions"
if (( ${#ordinary[@]} == 0 || ${#slow_off[@]} != 3 || ${#shown[@]} != 1 || ${#sequence[@]} < 4 )); then
    echo 'Could not enumerate every group of the assistant UI cases' >&2
    exit 1
fi

status=0
if [[ $mode == all || $mode == ordinary ]]; then
    "$runner" "${ordinary[@]}" || status=1
    "$runner" --companion-suites || status=1
    "$runner" "${slow_off[@]}" || status=1
fi
# The shown FCJ row took 395 s (r190). The held-term comparison took 328 s before splitting
# the rows, and shown Auto background took about 270 s (r187). Keep the ordinary watchdog.
if [[ $mode == all || $mode == shown ]]; then
    QTEST_FUNCTION_TIMEOUT=510000 "$runner" 'fitSequenceGoesOnPastFcjFromZero:Show actions on' || status=1
    QTEST_FUNCTION_TIMEOUT=420000 "$runner" 'aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine:Show actions on' || status=1
    QTEST_FUNCTION_TIMEOUT=390000 "$runner" 'assistantSequenceAdoptsAnAutoBackground:Show actions on' || status=1
    "$runner" "${shown[@]}" || status=1
fi
if [[ $mode == all || $mode == sequence ]]; then
    "$runner" "${sequence[@]}" || status=1
fi
exit "$status"
