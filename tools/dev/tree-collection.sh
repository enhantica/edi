#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Write the example collection of this checkout into a folder, for a local app build (ADR-0068):
#
#   bash tools/dev/tree-collection.sh <folder> [--fixed]
#
# It takes about 15 s, so a folder newer than everything it is made from is kept. The folder is replaced only by a
# complete one: a stopped or failed run leaves the last.
set -euo pipefail
cd "$(dirname "$0")/../.."
output="${1:?usage: tree-collection.sh <folder> [--fixed]}"
shift
stamp="$output/.made"
# Folders count too: removing or renaming a file changes its folder's time, not the file's.
inputs=(app/tutorials data/collection tools/data/build_collection.py
        tools/dev/example_metadata.py tools/checks/case_records.py tools/dev/tree-collection.sh)
if [ "${1:-}" = --fixed ]; then
    inputs+=(tests/fixtures/projects docs/user/tutorials)
else
    inputs+=(docs/user app/examples)
fi
if [ -f "$stamp" ] && [ -f "$output/index.json" ] && [ -z "$(find "${inputs[@]}" -newer "$stamp" -print -quit)" ]; then
    echo "tree-collection: $output is up to date"
    exit 0
fi
echo "tree-collection: writing this checkout's examples into $output"
fresh="$output.new"
rm -rf "$fresh"
mkdir -p "$fresh"
touch "$fresh/.made"  # before reading, so a file changed meanwhile is newer
python tools/data/build_collection.py populate "$fresh" "$@"
python tools/data/build_collection.py index "$fresh" "$@"
rm -rf "$output"
mv "$fresh" "$output"
