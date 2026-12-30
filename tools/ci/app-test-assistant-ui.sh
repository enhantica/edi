#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail

runner=${1:?Path to the Assistant or load-attempt Qt test program}
mode=${EDI_ASSISTANT_UI_CASES:-all}
part=${EDI_ASSISTANT_UI_PART:-1/1}  # of the cases of that mode, cut by tools/ci/assistant_split.py
case "$mode" in
    all|ordinary|shown|sequence|shown-sequence|load|load-first|load-middle|load-last) ;;
    *) echo "Unknown assistant UI case group: $mode" >&2; exit 2 ;;
esac
export QT_QPA_PLATFORM=offscreen
functions=$("$runner" -functions)
status=0
start=0
invoke() {
    start=$((start + 1))
    EDI_OUTCOME_START="$start" python3 tools/ci/outcomes.py "$phase" "$runner" "$@" || status=1
}
if [[ $mode == load ]]; then
    chosen=$(sed -nE 's/^([[:alnum:]_]+)\(\)$/\1/p' <<< "$functions" |
        python3 tools/ci/assistant_split.py "$runner" "$part")
    mapfile -t selectors <<< "$chosen"
    for phase in qt-list qt-run; do
        start=0
        if [[ $part == 1/* ]]; then
            EDI_OUTCOME_QT_INVENTORY=program invoke "${selectors[@]}"
        else
            invoke "${selectors[@]}"
        fi
    done
    exit "$status"
fi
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
    if [[ $mode == load-first ]]; then
        export EDI_OUTCOME_QT_INVENTORY=program
    fi
    for phase in qt-list qt-run; do
        python3 tools/ci/outcomes.py "$phase" "$runner" "${selectors[@]}" || status=1
    done
    exit "$status"
fi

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
        shownFitArbitratesDeliveredUserInput) shown+=("$name") ;;
        visibleFitSequence*|everyAssistantFitIsAClick|linkedScanNotFetchedIsFittedAlikeShownOrNot|optionalTermsStartAtZeroWhenShown)
            sequence+=("$name") ;;
        *)
            ordinary+=("$name") ;;
    esac
done <<< "$functions"
if (( ${#ordinary[@]} == 0 || ${#slow_off[@]} != 3 || ${#shown[@]} != 1 || ${#sequence[@]} < 4 )); then
    echo 'Could not enumerate every group of the assistant UI cases' >&2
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
    shown) run_body=false; shown_group=true ;;
    sequence) run_body=false; sequence_group=true ;;
    shown-sequence) run_body=false; shown_group=true; sequence_group=true ;;
esac

shown_fcj='fitSequenceGoesOnPastFcjFromZero:Show actions on'
shown_term='aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine:Show actions on'
shown_background='assistantSequenceAdoptsAnAutoBackground:Show actions on'

if [[ $part != */1 ]]; then
    cases=()
    if [[ $run_body == true ]]; then cases+=("${body[@]}"); fi
    if [[ $companions == true ]]; then cases+=("${slow_off[@]}"); fi
    if [[ $shown_group == true ]]; then
        cases+=("$shown_fcj" "$shown_term" "$shown_background" "${shown[@]}")
    fi
    if [[ $sequence_group == true ]]; then cases+=("${sequence[@]}"); fi
    chosen=$(printf '%s\n' "${cases[@]}" | python3 tools/ci/assistant_split.py "$runner" "$part")
    mapfile -t cases <<< "$chosen"
    for phase in qt-list qt-run; do
        start=0
        selectors=()
        for one in "${cases[@]}"; do
            # The three shown fit cases with watchdogs of their own, as below.
            case "$one" in
                "$shown_fcj") QTEST_FUNCTION_TIMEOUT=510000 invoke "$one" ;;
                "$shown_term") QTEST_FUNCTION_TIMEOUT=420000 invoke "$one" ;;
                "$shown_background") QTEST_FUNCTION_TIMEOUT=390000 invoke "$one" ;;
                *) selectors+=("$one") ;;
            esac
        done
        if [[ $companions == true && $part == 1/* ]]; then
            EDI_OUTCOME_QT_INVENTORY=companions invoke "${selectors[@]}"
            invoke --companion-suites
        elif (( ${#selectors[@]} > 0 )); then
            invoke "${selectors[@]}"
        fi
    done
    exit "$status"
fi

for phase in qt-list qt-run; do
    start=0
    if [[ $companions == true ]]; then
        EDI_OUTCOME_QT_INVENTORY=companions invoke "${body[@]}"
        invoke --companion-suites
        invoke "${slow_off[@]}"
    elif [[ $run_body == true ]]; then
        invoke "${body[@]}"
    fi
    # Keep the existing longer watchdogs for the three shown fit cases.
    if [[ $shown_group == true ]]; then
        QTEST_FUNCTION_TIMEOUT=510000 invoke "$shown_fcj"
        QTEST_FUNCTION_TIMEOUT=420000 invoke "$shown_term"
        QTEST_FUNCTION_TIMEOUT=390000 invoke "$shown_background"
        invoke "${shown[@]}"
    fi
    if [[ $sequence_group == true ]]; then
        invoke "${sequence[@]}"
    fi
done
exit "$status"
