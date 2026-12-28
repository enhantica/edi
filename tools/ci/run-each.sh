#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# Run every command given, each one argument, also after one that failed; exit 1 if any did.
set -u
[ "$#" -gt 0 ] || { echo "usage: run-each.sh COMMAND..." >&2; exit 2; }
status=0
for command in "$@"; do
    bash -c "$command" || { echo "run-each: exited $?: $command" >&2; status=1; }
done
exit "$status"
