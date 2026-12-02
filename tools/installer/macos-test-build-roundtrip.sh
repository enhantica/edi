#!/usr/bin/env bash
# SPDX-License-Identifier: BSD-3-Clause
set -euo pipefail
exec python3 "${BASH_SOURCE[0]%/*}/macos_first_launch.py" "$@"
