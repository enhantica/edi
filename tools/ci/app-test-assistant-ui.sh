#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail

runner=${1:?Path to the Assistant or load-attempt Qt test program}
mode=${EDI_ASSISTANT_UI_CASES:-all}
case "$mode" in
    all|ordinary|ordinary-first|ordinary-last|shown|sequence|shown-sequence|load-first|load-middle|load-last) ;;
    *) echo "Unknown assistant UI case group: $mode" >&2; exit 2 ;;
esac
export QT_QPA_PLATFORM=offscreen
functions=$("$runner" -functions)
status=0
list() {
    python3 tools/ci/outcomes.py qt-list "$runner" "$@" || status=1
}
run() {
    python3 tools/ci/outcomes.py qt-run "$runner" "$@" || status=1
}
if [[ $mode == load-* ]]; then
    # Inclusive boundaries from the complete load run's function order. Every
    # future function in that listing goes to one of the three steps as well.
    selectors=()
    group=load-first
    while IFS= read -r line; do
        [[ $line =~ ^[[:alnum:]_]+\(\)$ ]] || continue
        name=${line%\(\)}
        if [[ $mode == "$group" ]]; then selectors+=("$name"); fi
        if [[ $group == load-first && $name == createExperimentWaitsForALoadedStructure ]]; then
            group=load-middle
        elif [[ $group == load-middle && $name == aCopiedTemplateIsReadFromItsCopy ]]; then
            group=load-last
        fi
    done <<< "$functions"
    if [[ $group != load-last ]] || (( ${#selectors[@]} == 0 )); then
        echo 'Could not enumerate all three groups of load-attempt cases' >&2
        exit 1
    fi
    list "${selectors[@]}"
    run "${selectors[@]}"
    exit "$status"
fi

ordinary=()
ordinary_first=()
ordinary_last=()
slow_off=()
shown=()
sequence=()
first=true
while IFS= read -r line; do
    [[ $line =~ ^[[:alnum:]_]+\(\)$ ]] || continue
    name=${line%\(\)}
    case "$name" in
        fitSequenceGoesOnPastFcjFromZero|aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine|assistantSequenceAdoptsAnAutoBackground)
            slow_off+=("$name:Show actions off") ;;
        shownFitArbitratesDeliveredUserInput) shown+=("$name") ;;
        visibleFitSequence*|everyAssistantFitIsAClick|linkedScanNotFetchedIsFittedAlikeShownOrNot|optionalTermsStartAtZeroWhenShown)
            sequence+=("$name") ;;
        *)
            ordinary+=("$name")
            if [[ $first == true ]]; then ordinary_first+=("$name"); else ordinary_last+=("$name"); fi
            if [[ $name == autoFitOnY2o3FitsCoordinatesAndTensors ]]; then first=false; fi
            ;;
    esac
done <<< "$functions"
if (( ${#ordinary[@]} == 0 || ${#slow_off[@]} != 3 || ${#shown[@]} != 1 || ${#sequence[@]} < 4 )); then
    echo 'Could not enumerate every group of the assistant UI cases' >&2
    exit 1
fi
if [[ $mode == ordinary-* ]] && (( ${#ordinary_first[@]} == 0 || ${#ordinary_last[@]} == 0 )); then
    echo 'Could not enumerate both halves of the ordinary assistant UI cases' >&2
    exit 1
fi

body=()
run_body=true
companions=false
shown_group=false
sequence_group=false
case "$mode" in
    all) body=("${ordinary[@]}"); companions=true; shown_group=true; sequence_group=true ;;
    ordinary) body=("${ordinary[@]}"); companions=true ;;
    ordinary-first) body=("${ordinary_first[@]}") ;;
    ordinary-last) body=("${ordinary_last[@]}"); companions=true ;;
    shown) run_body=false; shown_group=true ;;
    sequence) run_body=false; sequence_group=true ;;
    shown-sequence) run_body=false; shown_group=true; sequence_group=true ;;
esac

shown_fcj='fitSequenceGoesOnPastFcjFromZero:Show actions on'
shown_term='aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine:Show actions on'
shown_background='assistantSequenceAdoptsAnAutoBackground:Show actions on'
selected=()
if [[ $run_body == true ]]; then selected=("${body[@]}"); fi
if [[ $companions == true ]]; then
    selected=(--companion-suites "${selected[@]}" "${slow_off[@]}")
fi
if [[ $shown_group == true ]]; then
    selected+=("$shown_fcj" "$shown_term" "$shown_background" "${shown[@]}")
fi
if [[ $sequence_group == true ]]; then
    selected+=("${sequence[@]}")
fi
list "${selected[@]}"

if [[ $run_body == true ]]; then
    run "${body[@]}"
fi
if [[ $companions == true ]]; then
    run --companion-suites
    run "${slow_off[@]}"
fi
# The shown FCJ row took 395 s (r190). The held-term comparison took 328 s before splitting
# the rows, and shown Auto background took about 270 s (r187). Keep the ordinary watchdog.
if [[ $shown_group == true ]]; then
    QTEST_FUNCTION_TIMEOUT=510000 run "$shown_fcj"
    QTEST_FUNCTION_TIMEOUT=420000 run "$shown_term"
    QTEST_FUNCTION_TIMEOUT=390000 run "$shown_background"
    run "${shown[@]}"
fi
if [[ $sequence_group == true ]]; then
    run "${sequence[@]}"
fi
exit "$status"
