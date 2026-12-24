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
from tests.fixtures.shape_freedom.generate import TERMS, structure_document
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


def _seeded(root, case_id):
    project = edi.Project.load(materialize(root, case_id, 'seeded'))
    return project, project.experiments[0].microstructure['phase']


def test_new_shape_starts_as_the_sphere_of_the_isotropic_width(tmp_path):
    _, row = _seeded(tmp_path / 'sphere', 'cw--cubic-m3m--1--size--carry-shape')
    row.size_model = 'shape'
    # A width of y / cos(theta) degrees is a Lorentzian of FWHM (pi / 180) y / wavelength in
    # 1/angstrom, whose integral breadth is pi / 2 times the FWHM. A sphere of diameter D has the
    # area-weighted size 2 D / 3 and the volume-weighted size 3 D / 4. The breadth
    # 1 / (2 * 2 D / 3) gives D = 270 wavelength / (pi^2 y) angstrom, and equal Lorentzian and
    # total breadths give tau = 2 (2 / 3) / (3 / 4) = 16 / 9.
    diameter = 27 * 1.54056 / (np.pi**2 * 0.14)
    lengths = [row.length_1.value, row.length_2.value, row.length_3.value]
    np.testing.assert_allclose(
        lengths, [diameter] * 3, rtol=1e-6, err_msg='The new shape is the equal sphere, in nm.'
    )
    assert row.size_tau.value == pytest.approx(16 / 9, rel=1e-6), (
        'A purely Lorentzian size is a sphere at its largest distribution parameter.'
    )
    assert [row.angle_1.value, row.angle_2.value, row.angle_3.value] == [0, 0, 0], (
        'A sphere starts without a tilt.'
    )
    assert (row.size_gauss.value, row.size_lorentz.value) == (0, 0), (
        'The width moves to the shape and is not counted twice.'
    )


def test_gaussian_size_starts_a_shape_at_the_smallest_tau(tmp_path):
    lengths = []
    for name, variance in (('narrow', 90), ('wide', 360)):
        _, row = _seeded(tmp_path / name, 'tof--cubic-m3m--1--size--carry-shape')
        row.size_lorentz.value = 0
        row.size_gauss.value = variance
        row.size_model = 'shape'
        assert row.size_tau.value == 1, 'No crystallite shape has a tau below 1.'
        lengths.append(row.length_1.value)
    # Four times the variance is twice the width, and a size is the inverse of its width.
    assert lengths[0] == pytest.approx(2 * lengths[1], rel=1e-6), (
        'A Gaussian size keeps its integral breadth in the new shape.'
    )


def test_prism_takes_no_larger_tau_than_a_cube_allows(tmp_path):
    _, row = _seeded(tmp_path / 'prism', 'cw--cubic-m3m--1--size--carry-shape')
    row.size_model = 'shape'
    length = row.length_1.value
    row.shape = 'prism'
    # Along its body diagonal T a cube overlaps its own copy moved by t in the fraction
    # (1 - t / T)^3, so the area-weighted size is T / 3, the volume-weighted size T / 2 and
    # tau = 2 (1 / 3) / (1 / 2) = 4 / 3.
    assert row.size_tau.value == pytest.approx(4 / 3, rel=1e-9), (
        'The tau of a sphere, 16 / 9, moves to the largest one of a cube.'
    )
    assert [row.length_1.value, row.length_2.value, row.length_3.value] == [length] * 3, (
        'The three edges of a cube stay one length.'
    )


def test_new_ellipsoid_starts_as_the_sphere_of_the_isotropic_width(tmp_path):
    project, row = _seeded(tmp_path / 'tensor', 'cw--triclinic--1--size--carry-ellipsoid')
    row.size_model = 'ellipsoid'
    # The GSAS-II size D in micrometres gives a width of 0.018 wavelength / (pi D cos(theta))
    # degrees. The tensor of a sphere is 1 / D^2 on its diagonal and 0 elsewhere.
    size = 0.018 * 1.54056 / (np.pi * 0.14)
    values = {
        item.basis_label: item.value.value
        for item in project.experiments[0].microstructure_size_coefficients
        if item.structure_id == 'phase'
    }
    diagonal = {label for label in values if label[-1] == label[-2]}
    assert (len(values), len(diagonal)) == (6, 3), (
        'A triclinic size tensor has six independent terms.'
    )
    for label, value in values.items():
        expected = 1 / size**2 if label in diagonal else 0
        assert value == pytest.approx(expected, rel=1e-6), f'{label} is the term of a sphere.'
    assert row.size_mixing.value == pytest.approx(1, rel=1e-9), (
        'A purely Lorentzian size stays purely Lorentzian.'
    )


def test_model_change_keeps_a_shape_that_an_alias_reads(tmp_path):
    project, row = _seeded(tmp_path / 'alias', 'cw--cubic-m3m--1--size--carry-shape')
    row.size_model = 'shape'
    length = row.length_1.value
    project.analysis.aliases.create(id='edge', param=row.length_1)
    with pytest.raises(ValueError, match='alias'):
        row.size_model = 'none'
    assert (row.size_model, row.length_1.value) == ('shape', length), (
        'A refused change leaves the model and its length as they were.'
    )


def test_size_model_needs_a_linked_structure(tmp_path):
    root = materialize(tmp_path / 'unlinked', 'cw--cubic-m3m--1--size--none')
    (root / 'structures/other.edi').write_text(structure_document('cubic-m3m', 'other'))
    project = edi.Project.load(root)
    rows = project.experiments[0].microstructure
    before = [(row.structure_id, row.size_model) for row in rows]
    # The row itself is refused, so no size model can be chosen for that structure.
    with pytest.raises(ValueError, match="'other' is not a structure the experiment links"):
        rows.create(structure_id='other')
    assert [(row.structure_id, row.size_model) for row in rows] == before, (
        'A refused row leaves the rows as they were.'
    )
