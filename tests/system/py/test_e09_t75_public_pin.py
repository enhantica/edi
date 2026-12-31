"""The public SDK pin command reads the repository-wide commit from TOML."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
SHA = 'a1' * 20


@pytest.mark.parametrize('source', ['root-and-platform', 'platform-only'])
def test_public_pin_command_uses_only_the_repository_activation_pin(tmp_path, source):
    pin = tmp_path / 'pixi.toml'
    platform = '[target.linux-64.activation.env]\nCRYSTA_COMMIT = "' + 'b2' * 20 + '"\n'
    root = f'[activation.env]\nCRYSTA_COMMIT = "{SHA}"\n'
    pin.write_text((root if source == 'root-and-platform' else '') + platform, encoding='utf-8')
    result = subprocess.run(
        [sys.executable, str(ROOT / 'tools/ci/crysta_sdk.py'), 'pins', str(pin)],
        capture_output=True,
        text=True,
        check=False,
        timeout=3,
    )
    if source == 'root-and-platform':
        assert result.returncode == 0 and result.stdout.strip() == SHA, (
            'The public pin command selects the repository-wide commit over a platform table'
        )
    else:
        assert result.returncode != 0 and 'pins no crysta commit' in result.stderr, (
            'A platform-only table cannot supply the repository-wide commit'
        )
