#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Build native app test programs together and run them at the same time (ADR-0147), beside a finished app build:
#
#   pixi run -e app --skip-deps bash tools/ci/app-test-programs.sh edi_one_tests edi_other_tests
#
# Each gets a home of its own, so none reads another's settings. Its output is printed when it has ended, then its
# result on a line of its own.
set -uo pipefail
cd "$(dirname "$0")/../.."
[ "$#" -gt 0 ] || { echo "app-test-programs: name a program" >&2; exit 2; }
work="$(mktemp -d "${RUNNER_TEMP:-${TMPDIR:-/tmp}}/edi-app-programs.XXXXXX")"
trap 'rm -rf "$work"' EXIT
export QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software
red=()
# One that does not compile keeps none of the others from running.
cmake --build build/app --target "$@" -j 4 -- -k 0
declare -A running
for name in "$@"; do
  if ! cmake --build build/app --target "$name" -j 4 >"$work/$name.log" 2>&1; then
    echo "app-test-programs: FAILED $name, which did not build"
    red+=("$name")
    continue
  fi
  mkdir "$work/$name"
  HOME="$work/$name" "build/app/app/$name" >"$work/$name.log" 2>&1 &
  running[$name]=$!
done
for name in "$@"; do
  [ -n "${running[$name]:-}" ] || continue
  wait "${running[$name]}"
  status=$?
  cat "$work/$name.log"
  if [ "$status" -eq 0 ]; then
    echo "app-test-programs: passed $name"
  else
    echo "app-test-programs: FAILED $name (exit $status)"
    red+=("$name")
  fi
done
if [ "${#red[@]}" -gt 0 ]; then
  printf 'app-test-programs: failed: %s\n' "${red[@]}" >&2
  exit 1
fi
