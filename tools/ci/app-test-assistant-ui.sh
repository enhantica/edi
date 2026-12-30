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

shown_fcj='fitSequenceGoesOnPastFcjFromZero:Show actions on'
shown_term='aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine:Show actions on'
shown_background='assistantSequenceAdoptsAnAutoBackground:Show actions on'
status=0
invoke() {
    start=$((start + 1))
    EDI_OUTCOME_START="$start" python3 tools/ci/outcomes.py "$phase" "$runner" "$@" || status=1
}

for phase in qt-list qt-run; do
    start=0
    if [[ $mode == all || $mode == ordinary ]]; then
        EDI_OUTCOME_QT_INVENTORY=companions invoke "${ordinary[@]}"
        invoke --companion-suites
        invoke "${slow_off[@]}"
    fi
    # Keep the existing longer watchdogs for the three shown fit cases.
    if [[ $mode == all || $mode == shown ]]; then
        QTEST_FUNCTION_TIMEOUT=510000 invoke "$shown_fcj"
        QTEST_FUNCTION_TIMEOUT=420000 invoke "$shown_term"
        QTEST_FUNCTION_TIMEOUT=390000 invoke "$shown_background"
        invoke "${shown[@]}"
    fi
    if [[ $mode == all || $mode == sequence ]]; then
        invoke "${sequence[@]}"
    fi
done
exit "$status"
