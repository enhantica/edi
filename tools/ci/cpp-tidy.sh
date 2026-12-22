#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# clang-tidy, the Clang Static Analyzer among its checks, over edi's own C++ (edi ADR-0093), with .clang-tidy's checks
# and any finding an error. It reads the compile commands of the app's build tree, so run app-build first; the Python
# bindings, which that tree leaves out, come from the core's tree (core-build).
#
#   cpp-tidy.sh           every file the selection below gives
#   cpp-tidy.sh <k>/<n>   part k of n: an even share of those files by tools/ci/static-costs.tsv (CI's
#                         `static · <platform> · k/n`)
#   cpp-tidy.sh list      those files as units (tools/ci/static_checks.py), without running clang-tidy
#   cpp-tidy.sh capture   every file, keeping run-clang-tidy's output and both databases in build/static-capture
#   cpp-tidy.sh apart     only the Clang Static Analyzer, on the files tools/ci/static-checks-apart.txt lists
#
# Those files take longer to analyse than a CI job may run, so the parts run their other checks and the analyzer runs
# in a part of its own, CI's `static · <platform> · apart`. capture and a whole run check them in one call.
#
# A run writes the units of the files run-clang-tidy reports it ran to build/static/processed/clang-tidy.txt (capture:
# build/static-capture), and `list` writes build/static/list/clang-tidy.txt; CI's `static · <platform>` joins them.
set -euo pipefail
cd "$(dirname "$0")/../.."
root="$(python3 -c 'from pathlib import Path; print(Path.cwd().as_posix())' | tr -d '\r')"
app_tree="${EDI_STATIC_APP_TREE:-build/app}"
if [ "${RUNNER_OS:-}" = Windows ]; then
    export MSYS2_ARG_CONV_EXCL='*'
fi
own="^$root/(core|cli|lib|app|assistant)/"
# The files tools/ci/static-checks-deferred.txt lists are skipped, as sources and as headers. A list of comments only
# skips nothing; a list that cannot be read stops the check rather than checking with no list.
list=tools/ci/static-checks-deferred.txt
[ -r "$list" ] || { echo "cpp-tidy: cannot read $list" >&2; exit 1; }
deferred="$({ grep -v '^#' "$list" || [ $? -eq 1 ]; } | sed 's/[.]/\\./g' | paste -sd '|' -)"
skip="^$root/(${deferred:-^})$"
alone=tools/ci/static-checks-apart.txt
[ -r "$alone" ] || { echo "cpp-tidy: cannot read $alone" >&2; exit 1; }
apart="$({ grep -v '^#' "$alone" || [ $? -eq 1 ]; } | sed 's/[.]/\\./g' | paste -sd '|' -)"
# The analyzer's checks as .clang-tidy enables them, so the two halves together are its whole list.
analyzer="-*,$(grep -E '^ +-?clang-analyzer-' .clang-tidy | tr -d ' ,' | paste -sd, -)"
status=0
for tree in "$app_tree" build/ci; do
    if [ ! -f "$tree/compile_commands.json" ]; then
        echo "cpp-tidy: $tree/compile_commands.json is missing; build that tree first (app-build, core-build)" >&2
        exit 1
    fi
done
mode="${1:-all}"
static_checks() { python3 tools/ci/static_checks.py "$@"; }
case "$mode" in
    all) out=build/static/processed header="part 1/1" ;;
    capture) out=build/static-capture header="part 1/1" ;;
    list) out=build/static/list header=full ;;
    apart) out=build/static/processed header="part apart" ;;
    *)
        static_checks part "$mode" 0 </dev/null || { echo "usage: cpp-tidy.sh [<k>/<n> | list | capture]" >&2; exit 2; }
        out=build/static/processed header="part $mode"
        ;;
esac
report="$out/clang-tidy.txt"
mkdir -p "$out"
rm -f "$out"/clang-tidy-*.log
printf '%s\n' "$header" >"$report"
# The parts place the files of every call in turn, each part reading the same earlier calls' files.
# A path under the repository: Windows' Python cannot open an MSYS temporary file.
earlier=build/static-earlier.txt
mkdir -p build
: >"$earlier"
# One run-clang-tidy call on a database and the regex of its files, or this mode's share of it. A part always names
# its files, since run-clang-tidy given none takes every file of the database.
tidy() {
    local call="$1" tree="$2" pattern="$3" selected log s=0
    local patterns=("$pattern") checks=()
    case "$call" in
        *-checks) checks=('-checks=-clang-analyzer-*') ;;
        *-analyzer) checks=(-checks="$analyzer") ;;
    esac
    selected="$(static_checks select "$root" "$tree" clang-tidy "$pattern")" || return 1
    case "$mode" in
        list) static_checks units "$root" clang-tidy "$call" "$tree" <<<"$selected" >>"$report" || return 1; return 0 ;;
        all | capture) ;;
        apart)
            if [ -n "${EDI_STATIC_BASE:-}" ]; then
                selected="$(python3 tools/ci/static_scope.py <<<"$selected")" || return 1
            fi
            [ -n "$selected" ] || return 0
            patterns_text="$(static_checks regexes <<<"$selected" | tr -d '\r')" || return 1
            mapfile -t patterns <<<"$patterns_text"
            ;;
        *)
            if [ -n "${EDI_STATIC_BASE:-}" ]; then
                selected="$(python3 tools/ci/static_scope.py <<<"$selected")" || return 1
            fi
            patterns_text="$(static_checks part "$mode" "$root" "$earlier" <<<"$selected" | static_checks regexes | tr -d '\r')" || return 1
            printf '%s\n' "$selected" >>"$earlier"
            [ -n "$patterns_text" ] || return 0
            mapfile -t patterns <<<"$patterns_text"
            ;;
    esac
    local tidy_runner=(run-clang-tidy)
    local header_filter="$own" exclude_filter="$skip"
    local warnings_as_errors='*'
    if [ "${RUNNER_OS:-}" = Windows ]; then
        # Pass a native script path to Pixi's Python, avoiding the MSYS shebang launcher.
        tidy_runner=(python "${CONDA_PREFIX:?run this in the cpp-lint pixi environment}/Library/bin/run-clang-tidy")
        # run-clang-tidy matches against native absolute paths.
        patterns=("${patterns[@]//\//[/\\\\]}")
        header_filter="${header_filter//\//[/\\\\]}"
        exclude_filter="${exclude_filter//\//[/\\\\]}"
        # Clang-tidy can report diagnostics in dependency headers when their notes reach edi code.
        # Check these warnings against their primary locations after the run.
        warnings_as_errors+=',-clang-analyzer-cplusplus.NewDelete,-clang-analyzer-optin.core.EnumCastOutOfRange'
    fi
    log="$out/clang-tidy-$call.log"
    "${tidy_runner[@]}" -quiet -p "$tree" -j "${EDI_TIDY_JOBS:-4}" "${checks[@]}" \
        -header-filter="$header_filter" -exclude-header-filter="$exclude_filter" \
        -warnings-as-errors="$warnings_as_errors" -extra-arg=-Wno-unknown-warning-option "${patterns[@]}" 2>&1 | tee "$log" || s=$?
    static_checks processed "$root" clang-tidy "$call" "$tree" "$log" >>"$report" || return 1
    if [ "${RUNNER_OS:-}" = Windows ] && [ "$s" -eq 0 ]; then
        static_checks tidy-warnings "$root" "$log" || return 1
    fi
    return "$s"
}
# Each file once: the bindings from the core's tree, everything else from the app's. A part runs the files listed apart
# twice: its other checks with the rest of the part, the analyzer in the part of its own.
own_files="(core/src|cli|app|assistant/native)/.*\.cpp"
case "$mode" in
    all | capture)
        tidy app "$app_tree" "^$root/(?!(${deferred:-^})$)$own_files$" || status=$?
        tidy bindings build/ci "^$root/lib/src/.*\.cpp$" || status=$?
        ;;
    apart)
        if [ -n "$apart" ]; then
            tidy app-analyzer "$app_tree" "^$root/(?!(${deferred:-^})$)($apart)$" || status=$?
        fi
        ;;
    *)
        tidy app "$app_tree" "^$root/(?!(${deferred:-^}|${apart:-^})$)$own_files$" || status=$?
        if [ -n "$apart" ]; then
            tidy app-checks "$app_tree" "^$root/(?!(${deferred:-^})$)($apart)$" || status=$?
            [ "$mode" != list ] || tidy app-analyzer "$app_tree" "^$root/(?!(${deferred:-^})$)($apart)$" || status=$?
        fi
        tidy bindings build/ci "^$root/lib/src/.*\.cpp$" || status=$?
        ;;
esac
if [ "$mode" = list ]; then
    cat "$report"
else
    echo "cpp-tidy: $(grep -c '^clang-tidy ' "$report" || true) compile commands of the files it ran, in $report"
fi
if [ "$mode" = capture ]; then
    for tree in "$app_tree" build/ci; do
        mkdir -p "$out/databases/$tree"
        cp "$tree/compile_commands.json" "$out/databases/$tree/"
    done
    {
        echo "root $root"
        echo "commit $(git rev-parse HEAD)"
        echo "clang-tidy $(clang-tidy --version | tr -s '\n ' ' ')"
    } >"$out/capture-clang-tidy.txt"
fi
exit "$status"
