#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
# edi ci-local: mirror the ON-MERGE Linux leg of .github/workflows/ ci.yml — NOT the PR tier. The
# ruled contract is ci-local ≡ merge-Linux exactly; the named irreducible residual is the `macOS` and
# `Windows` jobs, which no local box can run. Keep this list in lockstep with the workflow's non-PR
# path (the `Linux` job holds the native, core, CLI and app checks):
#   lint            -> pixi run check + format-check
#   Linux, core     -> pixi run core-build + crysta-consumer + group-full (the FULL suite:
#                                                  tests/unit + tests/integration + tests/system
#                                                  and the C++ tier; group-quick on a pull request)
#   Linux, CLI      -> pixi run cli-projects
#   notebooks       -> pixi run notebook-tests
#   docs            -> pixi run docs-build (strict)
#   Linux, app      -> pixi run app-verify
# plus the repo's own audit gates that run inside verify (per-pr-audit, generated-regions).
# The wall-clock wrapper (I6) is retired (no aggregate time gate; per-test tier bounds
# only).
set -euo pipefail
cd "$(dirname "$0")/../.."

echo "[ci-local] edi on-merge Linux leg (lockstep with .github/workflows/ci.yml non-PR path)"
# `merge-tasks` = the verify chain (verify IS the full chain). The
# two selections are now EQUAL (the P1.14 narrowing retired with the `heavy` marker), so this
# mirror differs from verify only in job composition, never in which tests run.
pixi run merge-tasks
echo "[ci-local] green — residual not covered locally: the macOS and Windows jobs"
