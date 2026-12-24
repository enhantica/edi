"""Observe loaded-number reuse and invalidation through both production view entry points."""

import json
import os
import shutil
import subprocess
from pathlib import Path
from types import SimpleNamespace

import edi
import gemmi
import pytest

from tests.conftest import crysta_reference_prefix
from tests.fixtures.loaded_correlation_cache.build_probe import (
    build_runtime_path,
    probe_environment,
)
from tests.fixtures.native_process import (
    fresh_pixi_environment,
    native_executable,
    native_static_library,
)

ROOT = Path(__file__).resolve().parents[3]
CASES = [
    'repeat',
    'name-rename',
    'coefficient-write',
    'same-value-write',
    'alias-replace',
    'alias-reorder',
    'tail-alias-replace',
    'second-coefficient-write',
    'owner-replace',
    'replace-undo',
    'clear-undo',
    'clear-write-undo',
    'file-switch',
]


@pytest.fixture(scope='module')
def cache_probe(tmp_path_factory):
    build = tmp_path_factory.mktemp('loaded-correlation-cache')
    core = native_static_library(
        Path(edi._edi.__file__).resolve().parents[2] / 'core/libedi_core.a'
    )
    pixi = shutil.which('pixi')
    assert pixi, 'The native view observer requires the selected Pixi environment manager'
    subprocess.run(
        [
            pixi,
            'run',
            '--frozen',
            '-e',
            'app',
            'python',
            str(ROOT / 'tests/fixtures/loaded_correlation_cache/build_probe.py'),
            '--root',
            str(ROOT),
            '--build',
            str(build),
            '--sdk',
            str(crysta_reference_prefix()),
            '--core',
            str(core),
        ],
        check=True,
        env=fresh_pixi_environment(),
    )
    directory = (build / 'cmake/qt-runtime-dir.txt').read_text(encoding='utf-8').strip()
    assert directory and Path(directory).is_absolute() and Path(directory).is_dir(), (
        'The native build publishes the existing absolute Qt runtime directory it actually links'
    )
    build_runtime_path(build)
    environment = probe_environment(build)
    if os.name == 'nt':
        print('CACHE_PROBE_PATH ' + environment['PATH'], flush=True)
    return SimpleNamespace(
        binary=native_executable(build / 'cmake/cache_probe'),
        environment=environment,
    )


def cells(frame):
    return {(cell['left'], cell['right']): cell['value'] for cell in frame['cells']}


@pytest.mark.parametrize('channel', ['rows', 'record'])
@pytest.mark.parametrize('scenario', CASES)
def test_loaded_numeric_cache_tracks_current_rows_and_recorded_coefficient_writes(
    cache_probe, channel, scenario
):
    observed = json.loads(
        subprocess.check_output(
            [str(cache_probe.binary), channel, scenario],
            text=True,
            env=cache_probe.environment,
        )
    )
    frames = observed['frames']
    assert observed['sameOwner'], 'The alias escapes must reach genuinely shared ownership blocks'
    assert all(frame['admitted'] for frame in frames), (
        'Native ItemVec admission must retain the actual row handles used by each publication'
    )
    base, ramp, curve = (
        'bank.background.base.coef',
        'bank.background.ramp.coef',
        'bank.background.curve.coef',
    )
    a = {(base, ramp): 0.5}
    b = {(base, curve): -0.25}
    if scenario == 'alias-reorder':
        expected = [a | b, a | b]
        reads = [2, 4]
        assert frames[0]['pointers'] == list(reversed(frames[1]['pointers'])), (
            'The reorder escape must exchange actual pointees under their one shared owner'
        )
    elif scenario == 'repeat':
        expected, reads = [a, a, a], [1, 1, 1]
    elif scenario == 'tail-alias-replace':
        expected = [a | b, a | {(curve, ramp): 0.125}]
        reads = [2, 4]
        assert frames[0]['pointers'][0] == frames[1]['pointers'][0], (
            'A tail-only replacement must keep the earlier row object unchanged'
        )
        assert frames[0]['pointers'][1] != frames[1]['pointers'][1], (
            'The tail escape must replace a later pointee under the same shared owner'
        )
    elif scenario == 'second-coefficient-write':
        expected = [a | b, a | {(base, curve): 0.125}]
        reads = [2, 4]
        assert frames[0]['pointers'] == frames[1]['pointers'], (
            'A later coefficient write must preserve every row object'
        )
        assert frames[0]['writes'][0] == frames[1]['writes'][0], (
            'The later-slot escape must leave the earlier coefficient unwritten'
        )
    elif scenario == 'owner-replace':
        expected, reads = [a, {(base, ramp): -0.875}], [1, 2]
        assert frames[0]['pointers'] == frames[1]['pointers'], (
            'Replacing an unbound row within its live owner must exercise address reuse'
        )
        assert frames[0]['writes'] != frames[1]['writes'], (
            'The new object at a reused address must carry its fresh coefficient identity'
        )
    elif scenario == 'name-rename':
        expected = [a, {('renamed.background.base.coef', 'renamed.background.ramp.coef'): 0.5}]
        reads = [1, 1]
    elif scenario in {'coefficient-write', 'same-value-write'}:
        expected = [a, {(base, ramp): -0.25 if scenario == 'coefficient-write' else 0.5}]
        reads = [1, 2]
        assert frames[0]['pointers'] == frames[1]['pointers'], (
            'Coefficient writes must reach the same still-live row object'
        )
        assert frames[0]['writes'] != frames[1]['writes'], (
            'The coefficient-write escape must carry its newly recorded write identity'
        )
    elif scenario == 'alias-replace':
        expected, reads = [a, b], [1, 2]
        assert frames[0]['pointers'] != frames[1]['pointers'], (
            'Alias replacement must change the pointee while preserving its ownership block'
        )
    elif scenario == 'replace-undo':
        expected, reads = [a, b, a], [1, 2, 3]
    elif scenario in {'clear-undo', 'clear-write-undo'}:
        expected = [a, {}, a if scenario == 'clear-undo' else {(base, ramp): -0.25}]
        reads = [1, 1, 1 if scenario == 'clear-undo' else 2]
        assert frames[1]['available'] == 0, (
            'Clearing current rows must leave no stale matrix cells'
        )
    else:
        other = {('other.background.base.coef', 'other.background.ramp.coef'): -0.25}
        expected = [a, b if channel == 'rows' else other, a]
        reads = [1, 2, 2] if channel == 'rows' else [2, 2, 2]
    assert [cells(frame) for frame in frames] == expected, (
        'Every loaded matrix must describe the current row object and coefficient at ' + scenario
    )
    assert [frame['reads'] for frame in frames] == reads, (
        'Unchanged repeats and name-only changes reuse numbers; changed input is read '
        'before display '
        'at ' + scenario
    )


@pytest.mark.parametrize('mode', ['single', 'joint'])
def test_fit_saved_by_an_earlier_release_keeps_its_correlations_and_numbers(cache_probe, mode):
    folder = ROOT / 'tests/fixtures/loaded_correlation_cache/release-26.20' / mode
    record = gemmi.cif.read_string(
        'data_analysis\n' + (folder / 'analysis/analysis.edi').read_text()
    ).sole_block()
    assert record.find_value('_fit_result.scope') is None, 'The release wrote no scope'
    shown = json.loads(
        subprocess.check_output(
            [str(cache_probe.binary), 'saved', str(folder)],
            text=True,
            env=cache_probe.environment,
        )
    )
    assert shown['scope'] == mode, 'Opening the project says what its fit was of (ADR-0154)'
    banks = {
        row[0]: row
        for row in record.find(
            '_fit_result_bank.', ['experiment_id', 'n_data_points', 'prof_wr_factor']
        )
    }
    assert [item['name'] for item in shown['experiments']] == list(banks), (
        'Every fitted experiment is shown'
    )
    pairs = record.find(
        '_fit_parameter_correlation.',
        ['parameter_unique_name_i', 'parameter_unique_name_j', 'correlation'],
    )
    for item in shown['experiments']:
        own = {
            (row[0], row[1]): float(row[2])
            for row in pairs
            if all(name.startswith(item['name'] + '.') for name in (row[0], row[1]))
        }
        assert own and cells(item) == own, 'The chart shows the saved pairs of its experiment'
        assert item['held'] and item['exit_reason'] == 'done', 'The saved fit is shown as a fit'
        assert item['n_data_points'] == int(banks[item['name']][1]), 'Its points are shown'
        assert item['prof_wr_factor'] == float(banks[item['name']][2]), 'Its own Rwp is shown'
        assert item['reduced_chi_square'] == float(
            record.find_value('_fit_result.reduced_chi_square')
        ), 'The reduced chi-square of the whole fit is shown'
