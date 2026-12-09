"""A model selector must publish its zero-width limit before a sample term is edited."""

import re
import subprocess
import sys
from collections import Counter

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
from tests.fixtures.shape_freedom.generate import TERMS
from tests.system.py.test_powder_calculation_cli import cli

DOMAIN_REASON = r'tau.*(?:outside|must be|bound)'
AXIS_REASON = r'axis.*Laue class.*equivalent reflections'
LIMIT = 1e-8
DOUBLET_REASON = r'(?i)doublet|wavelength|component'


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


def _free_names(project):
    return Counter(parameter.name for parameter in project.free_parameters)


@pytest.mark.parametrize('mode', ['cw', 'tof'])
@pytest.mark.parametrize('reopen', [False, True], ids=['live', 'reopened'])
@pytest.mark.parametrize('free_length', [False, True], ids=['fixed', 'free'])
def test_resuming_shape_starts_from_the_active_no_size_state(tmp_path, mode, reopen, free_length):
    case = f'{mode}--triclinic--2--size--shape'
    project = edi.Project.load(materialize(tmp_path / 'working', case))
    initial = _profile(project, 2)
    baseline_free = _free_names(project)
    assert baseline_free['scale'] > 0, 'An unrelated scale stays free across the whole transition.'
    _change_selector(project, 'size', 'shape')
    _invariant(initial, _profile(project, 2), LIMIT)
    assert _free_names(project) == baseline_free, 'A new Shape starts with its fields fixed.'

    shape = project.experiments[0].microstructure_shape['phase']
    shape.length_1.value, shape.length_2.value, shape.length_3.value = 11, 16, 23
    shape.size_tau.value = 1.16
    shape.length_1.free = free_length
    assert _free_names(project) == baseline_free + Counter({'length_1': int(free_length)}), (
        'The active anisotropic shape carries the requested state of its independent length.'
    )
    old_shape = _profile(project, 2)
    assert np.linalg.norm(old_shape[1][:, 1] - initial[1][:, 1]) > 1e-3 * np.linalg.norm(
        initial[1][:, 1]
    ), 'The old shape has resolved broadening that would reveal resurrection.'

    _change_selector(project, 'size', 'none')
    if reopen:
        saved = tmp_path / 'inactive'
        project.save_as(saved)
        project = edi.Project.load(saved)
    _invariant(initial, _profile(project, 2), LIMIT)
    assert _free_names(project) == baseline_free, 'An inactive shape has no free parameters.'
    _change_selector(project, 'size', 'shape')
    assert not (set(_free_names(project)) - set(baseline_free)) & TERMS, (
        'Reselecting Shape never revives its inactive fit flags.'
    )
    _invariant(initial, _profile(project, 2), LIMIT)
    assert _free_names(project) == baseline_free, 'Shape reselection preserves the full free set.'


def _doublet(tmp_path, setting='cubic-m3m'):
    project = materialize(
        tmp_path / 'doublet', f'cw--{setting}--1--size--carry-ellipsoid', 'seeded'
    )
    experiment = project / 'experiments/pattern.edi'
    text = experiment.read_text()
    text = text.replace(
        '_experiment_type.radiation_probe neutron',
        """_experiment_type.radiation_probe xray
_scattering_source.xray_dispersion none
_instrument.setup_polarization_coefficient 0.5
_instrument.setup_monochromator_twotheta 0
_instrument.setup_wavelength_2 1.615
_instrument.setup_wavelength_2_to_1_ratio 0.62""",
    )
    experiment.write_text(text)
    return edi.Project.load(project)


def _components(project):
    ratio = project.experiments[0].instrument.setup_wavelength_2_to_1_ratio
    original = ratio.value
    x, total = _profile(project, 1)
    try:
        ratio.value = 0
        primary_x, primary = _profile(project, 1)
    finally:
        ratio.value = original
    np.testing.assert_array_equal(primary_x, x, err_msg='Component isolation preserves the grid.')
    secondary = total[:, 0] - primary[:, 0]
    assert np.linalg.norm(secondary) > 0.1 * np.linalg.norm(primary[:, 0]), (
        'The unequal-wavelength line contributes a detectable second component.'
    )
    return x, np.column_stack((primary[:, 0], secondary))


@pytest.mark.parametrize('directional', ['shape', 'ellipsoid'])
@pytest.mark.parametrize('reverse', [False, True], ids=['outbound', 'return'])
def test_size_representation_change_preserves_both_wavelength_components(
    tmp_path, directional, reverse
):
    project = _doublet(tmp_path)
    experiment = project.experiments[0]
    ratio = experiment.instrument.setup_wavelength_2_to_1_ratio
    if reverse:
        old_ratio = ratio.value
        ratio.value = 0
        _change_selector(project, 'size', directional)
        ratio.value = old_ratio
    _assert_component_preserving_edit(
        project, 'size_model', 'isotropic' if reverse else directional
    )


def test_platelet_to_spheroid_preserves_both_wavelength_components(tmp_path):
    project = _doublet(tmp_path, 'orthorhombic')
    ratio = project.experiments[0].instrument.setup_wavelength_2_to_1_ratio
    old_ratio = ratio.value
    ratio.value = 0
    _change_selector(project, 'size', 'uniaxial')
    ratio.value = old_ratio
    row = project.experiments[0].microstructure['phase']
    assert row.size_axial_form == 'platelet', 'The Uniaxial phase begins with its Platelet form.'
    _assert_component_preserving_edit(project, 'size_axial_form', 'spheroid')


def _assert_component_preserving_edit(project, selector, model):
    experiment = project.experiments[0]
    row = experiment.microstructure['phase']
    ratio = experiment.instrument.setup_wavelength_2_to_1_ratio
    original = getattr(row, selector)
    before = _components(project)
    free = _free_names(project)
    assert free['scale'] > 0 and ratio.value > 0, (
        'Both wavelengths are active at the edit and an unrelated scale is free.'
    )
    refusal = None
    try:
        setattr(row, selector, model)
    except (ValueError, RuntimeError) as error:
        refusal = str(error)
    if refusal is not None:
        assert re.search(DOUBLET_REASON, refusal), (
            'A refused conversion explains the two-wavelength representation limit.'
        )
        assert getattr(row, selector) == original, (
            'A non-equivalent conversion is refused before replacing the active model.'
        )
    else:
        assert getattr(row, selector) == model, (
            'A representation-preserving conversion selects its target.'
        )
    assert _free_names(project) == free, 'A size conversion preserves the unaffected free set.'
    _invariant(before, _components(project), LIMIT)


@pytest.mark.parametrize('directional', ['shape', 'ellipsoid'])
def test_doublet_allows_a_representable_zero_width_conversion(tmp_path, directional):
    project = _doublet(tmp_path)
    row = project.experiments[0].microstructure['phase']
    row.size_lorentz.value = 0
    before = _components(project)
    flags = _free_names(project)
    for model in (directional, 'isotropic'):
        _change_selector(project, 'size', model)
        _invariant(before, _components(project), LIMIT)
        assert _free_names(project) == flags, 'An exact doublet conversion preserves the free set.'
