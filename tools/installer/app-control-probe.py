# SPDX-License-Identifier: BSD-3-Clause
"""Exercise the release's payload selection with a temporary Windows test certificate."""

import subprocess
import sys
from pathlib import Path
from unittest.mock import patch

import build

stage = Path(sys.argv[1])
thumbprint = sys.argv[2]
tool = build.signtool()


def sign_test_image(path: Path) -> None:
    if subprocess.run([tool, 'verify', '/pa', '/q', path], check=False).returncode == 0:
        return
    subprocess.run([tool, 'sign', '/sha1', thumbprint, '/fd', 'sha256', path], check=True)
    subprocess.run([tool, 'verify', '/pa', path], check=True)


with (
    patch.object(build, 'windows_signing', return_value=True),
    patch.object(build, 'sign_windows', side_effect=sign_test_image),
):
    build.sign_release_executables(stage)
