"""The shared native environment transports the Unicode catalogue unchanged."""

import json
import os
import subprocess
import sys
import tomllib
from pathlib import Path

import pytest

from tests.fixtures.example_catalogue.current_selection import APP_ONLY_IDS

pytestmark = pytest.mark.live_examples(
    'The packaged catalogue must preserve its actual non-ASCII labels.'
)

ROOT = Path(__file__).resolve().parents[3]


def test_declared_utf8_mode_reads_and_emits_the_real_catalogue_in_a_legacy_locale():
    mode = tomllib.loads((ROOT / 'pixi.toml').read_text(encoding='utf-8'))['activation']['env'][
        'PYTHONUTF8'
    ]
    assert mode == '1', 'Declared utf8 mode reads and emits the real catalogue in a legacy locale.'
    env = {**os.environ, 'LC_ALL': 'C', 'PYTHONCOERCECLOCALE': '0', 'PYTHONUTF8': mode}
    probe = subprocess.run(
        [sys.executable, '-c', 'import sys; assert sys.flags.utf8_mode == 1'],
        env=env,
        capture_output=True,
        check=False,
    )
    assert probe.returncode == 0, (
        'Declared utf8 mode reads and emits the real catalogue in a legacy locale. Observed: '
        + str(probe.stderr)
    )
    run = subprocess.run(
        [sys.executable, str(ROOT / 'tools/checks/case_records.py'), '--json'],
        cwd=ROOT,
        env=env,
        capture_output=True,
        check=False,
    )
    assert run.returncode == 0, (
        'Declared utf8 mode reads and emits the real catalogue in a legacy locale. Observed: '
        + str(run.stderr)
    )
    rows = json.loads(run.stdout.decode('utf-8'))
    registry = json.loads((ROOT / 'app/examples/metadata.json').read_text(encoding='utf-8'))
    app_only = set(APP_ONLY_IDS)
    assert app_only <= set(registry['examples']), (
        'The desktop catalogue includes both declared app-only examples'
    )
    assert {row['id'] for row in rows} == set(registry['examples']) - app_only, (
        'Legacy-locale CLI output retains every shared example and excludes the app-only projects'
    )
    assert any('₂' in row['title'] for row in rows), (
        'Declared utf8 mode reads and emits the real catalogue in a legacy locale.'
    )
