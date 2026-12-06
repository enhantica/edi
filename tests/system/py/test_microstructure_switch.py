"""A model selector must publish its zero-width limit before a sample term is edited."""

import re
import subprocess
import sys

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures.model_switch.generate import (
    CASES,
    INVALID,
    SEEDED,
    choices,
    cubic_uniaxial,
    materialize,
)
from tests.fixtures.shape_freedom.cif_readback import microstructure_loops
from tests.system.py.test_powder_calculation_cli import cli

DOMAIN_REASON = r'tau.*(?:outside|must be|bound)'
AXIS_REASON = r'axis.*Laue class.*equivalent reflections'


def _profile(project, phases):
    project.calculate()
    data = project.experiments[0].data
    axis = np.asarray(data.axis()).copy()
    total = np.asarray(data.intensity_calc).copy()
    components = np.asarray(data.component_intensities_net).copy()
    assert axis.size > 100 and total.shape == axis.shape, (
        'A model must publish a calculated value on every measured point.'
    )
    assert components.shape == (axis.size, phases) and np.isfinite(components).all(), (
        'Every linked phase must contribute a finite curve on the measured grid.'
    )
    assert np.isfinite(total).all() and (components.max(axis=0) > 0).all(), (
        'A successful calculation must publish positive Bragg signal for each phase.'
    )
    return axis, np.column_stack((total, components))


def _change_selector(project, family, model):
    experiment = project.experiments[0]
    if 'phase' not in experiment.microstructure:
        experiment.microstructure.create(structure_id='phase')
    row = experiment.microstructure['phase']
    key = f'{family}_model'
    assert getattr(row, key) != model, 'A change starts from another microstructure model.'
    setattr(row, key, model)
    assert getattr(row, key) == model, 'The requested model is selected in ordinary Python.'


def _invariant(before, after, tolerance):
    before_x, before_y = before
    after_x, after_y = after
    np.testing.assert_array_equal(after_x, before_x, err_msg='Switching never changes the grid.')
    scale = np.linalg.norm(before_y, axis=0)
    relative = np.linalg.norm(after_y - before_y, axis=0) / scale
    assert np.isfinite(relative).all() and (relative <= tolerance).all(), (
        f'A neutral model switch preserves total and phase intensities, relative L2 {relative}.'
    )


@pytest.mark.parametrize('case_id', CASES + SEEDED)
def test_python_model_switch_preserves_calculated_pattern(tmp_path, case_id):
    _, _, phases, family, model = choices(case_id)
    stage = 'seeded' if case_id in SEEDED else 'working'
    project = edi.Project.load(materialize(tmp_path / case_id, case_id, stage))
    before = _profile(project, phases)
    if case_id in SEEDED:
        none = edi.Project.load(materialize(tmp_path / 'no-size', case_id, 'working'))
        _, no_size = _profile(none, phases)
        assert np.linalg.norm(before[1][:, 1] - no_size[:, 1]) > 1e-3 * np.linalg.norm(
            no_size[:, 1]
        ), 'The incumbent isotropic size supplies observable broadening before transfer.'
    if cubic_uniaxial(case_id):
        with pytest.raises(ValueError, match=AXIS_REASON):
            _change_selector(project, family, model)
    else:
        _change_selector(project, family, model)
    _invariant(before, _profile(project, phases), 1e-8)


def _calc_command(root):
    return subprocess.run(
        [sys.executable, '-m', 'edi', 'calc', str(root), '--threads', '1', '--report', 'machine'],
        capture_output=True,
        text=True,
        timeout=8,
        check=False,
    )


def _cli_profile(root):
    result = _calc_command(root)
    assert result.returncode == 0 and 'record=calc\n' in result.stdout, (
        'The CLI must calculate the selected model and publish it: ' + result.stderr
    )
    text = (root / 'experiments/pattern.edi').read_text(encoding='utf-8')
    loop = re.search(r'(?m)^loop_\n_data_calc\.point_id\n', text)
    assert loop is not None, 'A successful CLI calculation publishes its full calculated loop.'
    block = gemmi.cif.read_string('data_profile\n' + text[loop.start() :]).sole_block()
    x = np.asarray(list(block.find_values('_data_calc.x')), dtype=float)
    y = np.asarray(list(block.find_values('_data_calc.intensity_calc')), dtype=float)
    assert x.size > 100 and x.shape == y.shape and np.isfinite(y).all() and y.max() > 0, (
        'The CLI publishes a finite, nonempty calculated pattern, with positive Bragg signal.'
    )
    return x, y


@pytest.mark.parametrize('case_id', CASES + SEEDED)
def test_cli_model_switch_preserves_calculated_pattern(tmp_path, case_id):
    stage = 'seeded' if case_id in SEEDED else 'working'
    source = materialize(tmp_path / 'working', case_id, stage)
    target = tmp_path / 'switched'
    _, _, _, family, model = choices(case_id)
    # The calculate command takes a project. A Shape switch must first
    # initialize its geometry through the public selector and save that result.
    if case_id in SEEDED or model == 'shape':
        project = edi.Project.load(source)
        _change_selector(project, family, model)
        project.save_as(target)
    else:
        materialize(target, case_id, 'selected')
    before = _cli_profile(source)
    if cubic_uniaxial(case_id):
        _assert_cli_refusal(_calc_command(target), AXIS_REASON)
        return
    # The CLI's serialized intensities carry six significant digits.
    _invariant(before, _cli_profile(target), 1e-5)
    rows = microstructure_loops(target).get('microstructure', [])
    phase = next((row for row in rows if gemmi.cif.as_string(row['structure_id']) == 'phase'), {})
    assert gemmi.cif.as_string(phase.get(f'{family}_model', 'none')) == model, (
        'The CLI must retain the selected model in the written experiment.'
    )


@pytest.mark.parametrize('case_id', INVALID)
def test_python_and_cli_explain_unavailable_calculation(tmp_path, case_id):
    root = materialize(tmp_path / case_id, case_id)
    project = edi.Project.load(root)
    with pytest.raises((edi.IoError, RuntimeError, ValueError), match=DOMAIN_REASON):
        project.calculate()
    with pytest.raises((edi.IoError, RuntimeError, ValueError), match=DOMAIN_REASON):
        project.fit()
    commands = (
        _calc_command(root),
        subprocess.run(
            [str(cli()), 'fit', str(root), '--dry', '--report', 'machine', '--cores', '1'],
            capture_output=True,
            text=True,
            timeout=8,
            check=False,
        ),
    )
    for result in commands:
        _assert_cli_refusal(result, DOMAIN_REASON)
    text = (root / 'experiments/pattern.edi').read_text(encoding='utf-8')
    assert '_data_calc.intensity_calc' not in text, (
        'A failed CLI calculation does not publish an unavailable calculated curve.'
    )


def _assert_cli_refusal(result, reason):
    assert result.returncode != 0 and 'status=error' in result.stdout, (
        'An unavailable pattern must produce an error record and nonzero CLI exit.'
    )
    assert re.search(reason, result.stderr, re.IGNORECASE), (
        'The CLI explains the physical cause of the refused pattern: ' + result.stderr
    )
