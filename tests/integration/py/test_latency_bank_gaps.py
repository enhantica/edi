# SPDX-License-Identifier: BSD-3-Clause
"""The latency comparison names what it did not compare, and nothing calls it a CI gate."""

from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
TOOL = ROOT / 'tools/ci/latency_bank.py'
BANKED = {'S1': ('latency', 'overhead'), 'S3': ('presentation',), 'V1': ('presentation',)}


def _check(folder: Path, machine: str, measured: dict[str, tuple[str, ...]], *more_rows: dict):
    """Compare a table of 10 ms medians with a bank of the same values, margin 2 ms."""
    value = {'banked_ms': 10.0, 'margin_ms': 2.0, 'values_ms': [10.0] * 10}
    rows = [
        {'dataset': 'D1', 'scenario': scenario, 'metrics': dict.fromkeys(metrics, value)}
        for scenario, metrics in BANKED.items()
    ]
    rows += [row | {'metrics': {'latency': value}} for row in more_rows]
    table = {
        'schema': 1,
        'machine': machine,
        'rows': [
            {'dataset': 'D1', 'scenario': s} | {m: {'median_ms': 10.0} for m in metrics}
            for s, metrics in measured.items()
        ],
    }
    (folder / 'bank.json').write_text(
        json.dumps({'schema': 1, 'machines': {'desk': {'rows': rows}}})
    )
    (folder / 'table.json').write_text(json.dumps(table))
    command = [sys.executable, str(TOOL), '--check', '--table', str(folder / 'table.json')]
    return subprocess.run(
        [*command, '--bank', str(folder / 'bank.json')],
        capture_output=True,
        text=True,
        check=False,
    )


@pytest.mark.parametrize(
    ('measured', 'missing'),
    [
        # The structure view's V1 belongs to another probe, so its absence is never reported here.
        ({'S1': ('latency', 'overhead'), 'S3': ('presentation',)}, None),
        ({'S1': ('latency', 'overhead')}, 'D1 S3 presentation'),
        ({'S3': ('presentation',)}, 'D1 S1 latency, D1 S1 overhead'),
    ],
)
def test_banked_medians_that_a_table_lacks_are_named(tmp_path, measured, missing) -> None:
    done = _check(tmp_path, 'desk', measured)
    assert done.returncode == 0, f'the comparison itself passes: {done.stderr}'
    said = [line for line in done.stdout.splitlines() if 'not in this table' in line]
    expected = [f'latency-bank: banked on desk and not in this table: {missing}']
    assert said == (expected if missing else []), 'the banked medians left out are named'


@pytest.mark.parametrize('unnamed', [{'dataset': 'D9'}, {'dataset': 'D9', 'scenario': ''}])
def test_a_bank_row_without_a_scenario_is_passed_over(tmp_path, unnamed) -> None:
    done = _check(tmp_path, 'desk', {'S1': ('latency', 'overhead')}, unnamed)
    assert done.returncode == 0, f'the comparison itself passes: {done.stderr}'
    said = [line for line in done.stdout.splitlines() if 'not in this table' in line]
    assert said == ['latency-bank: banked on desk and not in this table: D1 S3 presentation'], (
        'the row without a scenario is not among the named ones'
    )


def test_a_hosted_machine_is_refused_and_the_documents_say_so(tmp_path) -> None:
    done = _check(tmp_path, 'GitHub Actions 1000006604', {'S3': ('presentation',)})
    assert done.returncode == 1, 'a machine without banked medians is refused'
    assert 'has no bank rows' in done.stdout + done.stderr, 'the refusal says why'
    tasks = (ROOT / 'pixi.toml').read_text(encoding='utf-8')
    assert 'latency_bank.py --check` is what the ratchet gate calls' not in tasks, (
        'pixi.toml calls the comparison no CI gate'
    )
    assert '`bank_frames` dispatch' not in tasks, 'no workflow has that input any more'
    workflows = (ROOT / '.github/workflows').glob('*.yml')
    assert not any('bank_frames' in file.read_text(encoding='utf-8') for file in workflows), (
        'no workflow banks frame times'
    )
