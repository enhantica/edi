#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# The checks that run an instrumented app of their own (ci-shards.json `selector`), in CI's selector job, which
# fetches each backend's built app and receipt. tools/ci/core-tests.sh and tools/ci/system-tests-part.sh leave them out.
set -euo pipefail
mapfile -t files < <(python tools/ci/selector_files.py)
export EDI_OUTCOME_PART=selector
exec python -m pytest -p tools.ci.outcomes "${files[@]}" -q "$@"
