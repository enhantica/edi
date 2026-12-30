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
if [[ -n ${EDI_OUTCOMES:-} && -n ${EDI_OUTCOME_PART:-} ]]; then
    selected=()
    if [[ $mode == all || $mode == ordinary ]]; then
        selected+=(--companion-suites "${ordinary[@]}" "${slow_off[@]}")
    fi
    if [[ $mode == all || $mode == shown ]]; then
        selected+=("$shown_fcj" "$shown_term" "$shown_background" "${shown[@]}")
    fi
    if [[ $mode == all || $mode == sequence ]]; then
        selected+=("${sequence[@]}")
    fi
    python3 tools/ci/outcomes.py qt-list "$runner" "${selected[@]}" || status=1
fi

run() {
    python3 tools/ci/outcomes.py qt-run "$runner" "$@"
}

if [[ $mode == all || $mode == ordinary ]]; then
    run "${ordinary[@]}" || status=1
    run --companion-suites || status=1
    run "${slow_off[@]}" || status=1
fi
# The shown FCJ row took 395 s (r190). The held-term comparison took 328 s before splitting
# the rows, and shown Auto background took about 270 s (r187). Keep the ordinary watchdog.
if [[ $mode == all || $mode == shown ]]; then
    QTEST_FUNCTION_TIMEOUT=510000 run "$shown_fcj" || status=1
    QTEST_FUNCTION_TIMEOUT=420000 run "$shown_term" || status=1
    QTEST_FUNCTION_TIMEOUT=390000 run "$shown_background" || status=1
    run "${shown[@]}" || status=1
fi
if [[ $mode == all || $mode == sequence ]]; then
    run "${sequence[@]}" || status=1
fi
exit "$status"
