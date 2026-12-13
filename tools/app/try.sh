#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail

exec python3 "$(dirname -- "$0")/try_app.py" "$@"
