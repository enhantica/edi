"""Nonzero amplitudes in the published CoSiO basis cross the normal model boundary."""

import importlib
import math
import shutil
from contextlib import suppress
from pathlib import Path

import gemmi
import numpy as np
import pytest
from edi.verification import restrict_to_included

from tests.conftest import corpus_case_dir
from tests.fixtures.magnetic_pnma import reference
from tests.fixtures.symmetry_mode_fitting import rotational as ref

ROOT = Path(__file__).resolve().parents[3]
REFERENCE = ROOT / 'tests/fixtures/magnetic_modes/cosio-nonzero-algebraic.mcif'
API = 'edi'
EXPECTED = (0.0, 1.5, 0.0, 2.0)


def load_structure():
    api = importlib.import_module(API)
    return api.StructureFactory.from_cif_str(REFERENCE.read_text())


def amplitudes(structure):
    result = [parameter for parameter in structure.parameters if parameter.name == 'value']
    assert len(result) == len(EXPECTED), (
        'Each imported CoSiO mode becomes one ordinary model-owned amplitude parameter'
    )
    return result


def test_imported_amplitudes_are_parameters_in_the_file_basis():
    structure = load_structure()
    parameters = amplitudes(structure)
    assert [parameter.value for parameter in parameters] == pytest.approx(EXPECTED, abs=1e-8), (
        'Imported amplitudes retain the independent file basis and its nonzero values'
    )
    for parameter in parameters:
        parameter.free = True
        assert parameter.free, 'Every imported magnetic amplitude can be freed for fitting'
        parameter.free = False
        assert not parameter.free, 'Every imported magnetic amplitude can be fixed again'


@pytest.mark.parametrize('value', [-2.5, 0.0, 3.25])
def test_amplitude_edits_update_the_moments_through_the_imported_basis(value):
    structure = load_structure()
    parameters = amplitudes(structure)
    parameters[1].value = value
    moments = {moment.id: moment for moment in structure.atom_site_moment}
    assert moments['Co1_1'].crystalaxis_y.value == pytest.approx(value / 2, abs=1e-8), (
        'The four-site unit-normalised Co1 mode gives half its amplitude on each site'
    )
    assert moments['Co2_1'].crystalaxis_y.value == pytest.approx(1.0, abs=1e-8), (
        'Changing a Co1 amplitude preserves the independent Co2 mode'
    )
    assert [parameter.value for parameter in parameters] == pytest.approx(
        [0, value, 0, 2], abs=1e-8
    ), 'An amplitude edit and its component conversion preserve every other mode'


def test_nonfinite_amplitude_edit_preserves_the_model():
    structure = load_structure()
    parameters = amplitudes(structure)
    before = [parameter.value for parameter in parameters]
    for value in (float('nan'), float('inf'), -float('inf')):
        with pytest.raises((ValueError, RuntimeError)):
            parameters[1].value = value
        assert [parameter.value for parameter in parameters] == before, (
            'A refused amplitude edit preserves the complete set of mode parameters'
        )


def test_imported_mode_amplitudes_survive_project_save_and_reopen(tmp_path):
    api = importlib.import_module(API)
    structure_name = 'isodistort-output'
    experiment = (
        (reference.ROOT / 'experiment.edi').read_text().replace('\ncosio ', f'\n{structure_name} ')
    )
    source = reference.project(tmp_path / 'input', REFERENCE.read_text(), experiment)
    project = api.Project.load(source)
    parameters = amplitudes(project.structures[structure_name])
    parameters[1].value = -2.5
    parameters[1].free = True
    destination = tmp_path / 'mode-project'
    project.save_as(destination)
    reopened = api.Project.load(destination)
    restored = amplitudes(reopened.structures[structure_name])
    assert [parameter.value for parameter in restored] == pytest.approx([0, -2.5, 0, 2]), (
        'A saved mode-based project retains the edited amplitudes in its imported basis'
    )
    assert restored[1].free, 'The saved amplitude retains its freedom flag on reopen'


def test_monoclinic_spherical_coordinates_use_the_cartesian_metric():
    api = importlib.import_module(API)
    source = ROOT / 'tests/fixtures/symmetry_mode_fitting/monoclinic.edi'
    structure = api.StructureFactory.from_cif_str(source.read_text())
    spherical = structure.atom_site_moment[0].spherical
    beta = math.radians(107)
    x = 1.7 + 2.3 * math.cos(beta)
    y = -0.9
    z = 2.3 * math.sin(beta)
    modulus = math.sqrt(x * x + y * y + z * z)
    expected = (
        modulus,
        math.degrees(math.acos(z / modulus)),
        math.degrees(math.atan2(y, x)) % 360,
    )
    actual = (spherical.modulus.value, spherical.polar.value, spherical.azimuth.value)
    assert actual == pytest.approx(expected, abs=1e-10), (
        'Spherical coordinates use unit crystal axes and the monoclinic metric in degrees'
    )


def test_a_crysta_fitted_spherical_project_opens_with_its_physical_moment(tmp_path):
    api = importlib.import_module(API)
    source = ROOT / 'tests/fixtures/symmetry_mode_fitting/crysta-spherical-fit'
    project = api.Project.load(shutil.copytree(source, tmp_path / 'input'))
    moment = project.structure.atom_site_moment['A']
    polar, azimuth = map(math.radians, [50, 33])
    x = 1.2 * math.sin(polar) * math.cos(azimuth)
    y = 1.2 * math.sin(polar) * math.sin(azimuth)
    z = 1.2 * math.cos(polar)
    angle = math.radians(105)
    expected = [x - z / math.tan(angle), y, z / math.sin(angle)]
    assert project.structure.cell.angle_beta.value == pytest.approx(105, abs=1e-4), (
        'The interchange preserves the fitted cell angle'
    )
    assert [getattr(moment, 'crystalaxis_' + axis).value for axis in 'xyz'] == pytest.approx(
        expected, abs=1e-5
    ), 'Opening the fitted spherical row recovers the independent moment in the native cell'
    project.analysis.calculate()
    data = project.experiments['bank'].data
    observed = np.asarray(data.intensity_meas)
    calculated = np.asarray(data.intensity_calc)
    assert np.linalg.norm(calculated - observed) < 1e-4 * np.linalg.norm(observed), (
        'The imported fitted cell and moment reproduce the independently authored peak'
    )
    output = tmp_path / 'saved'
    project.save_as(output)
    moment = api.Project.load(output).structure.atom_site_moment['A']
    assert [getattr(moment, 'crystalaxis_' + axis).value for axis in 'xyz'] == pytest.approx(
        expected, abs=1e-5
    ), 'Saving and reopening in edi preserves the physically fitted magnetic moment'


@pytest.mark.parametrize('case', ['rotational-only', 'mixed'])
@pytest.mark.parametrize('route', ['project', 'factory'])
def test_rotations_never_enter_the_generic_free_set(tmp_path, case, route):
    api = importlib.import_module(API)
    folder = ref.project(tmp_path / 'input', case)
    if route == 'project':
        project = api.Project.load(folder)
        structure = project.structures[ref.STRUCTURE]
    else:
        text = (folder / 'structures/cosio.edi').read_text()
        structure = api.StructureFactory.from_cif_str(text)
    mode_rows = [parameter for parameter in structure.parameters if parameter.name == 'value']
    editable = []
    for parameter in mode_rows:
        with suppress(ValueError, RuntimeError):
            parameter.free = True
        if parameter.free:
            editable.append(parameter.value)
            parameter.free = False
        assert parameter.free is False, 'The generic path can leave every mode fixed'
    source = reference.columns(ref.CHILD)
    families = () if case == 'rotational-only' else ('displacive', 'occupancy', 'strain')
    expected = [
        float(value) for family in families for value in source[f'_iso_{family}mode_value']
    ]
    assert sorted(editable) == pytest.approx(sorted(expected), abs=1e-8), (
        'The editable set matches the external fit families and excludes every rotational mode'
    )


@pytest.fixture(scope='module')
def d20_peak_window():
    experiment_file = corpus_case_dir('cosio-d20-s4') / 'project/experiments/d20.edi'
    block = gemmi.cif.read_file(str(experiment_file)).sole_block()
    angles = block.find_loop('_data.two_theta')
    loop = angles.get_loop()
    # Keep the measured peak near 28° and its surrounding baseline.
    rows = [index for index, angle in enumerate(angles) if 26 <= float(angle) <= 31]
    width = loop.width()
    values = loop.values
    loop.set_all_values([
        [values[row * width + column] for row in rows] for column in range(width)
    ])
    # The scale is the only fitted parameter. Load the other D20 parameters fixed.
    return block.as_string().replace('()', '')


@pytest.mark.parametrize('case', ['rotational-only', 'mixed'])
def test_signed_rotations_survive_calculate_fit_save_and_reopen(tmp_path, case, d20_peak_window):
    api = importlib.import_module(API)
    source = ref.project(tmp_path / 'input', case, experiment=d20_peak_window)
    project = api.Project.load(source)
    experiment = project.experiments['d20']
    project.analysis.calculate()
    calculated = restrict_to_included(experiment, experiment.data.intensity_calc)
    assert np.all(np.isfinite(calculated)) and np.any(calculated != 0), (
        'The imported project calculates a finite, nonzero powder signal'
    )
    for parameter in project.parameters:
        if parameter.free:
            parameter.free = False
    free_scale = experiment.linked_structures[ref.STRUCTURE].scale
    free_scale.free = True
    assert project.analysis.fit().iterations > 0, (
        'The solver takes a step with the linked scale as its only free parameter'
    )
    assert math.isfinite(free_scale.value), 'The powder fit completes with the linked scale free'

    output = tmp_path / 'saved'
    project.save_as(output)
    saved = output / 'structures' / f'{ref.STRUCTURE}.edi'
    block = gemmi.cif.read_file(str(saved)).sole_block()
    amplitudes = [gemmi.cif.as_number(v) for v in block.find_values('_iso_rotationalmode_value')]
    assert amplitudes == pytest.approx(ref.ROTATIONS, abs=1e-8), (
        'Exactly one rotational declaration preserves every externally authored signed amplitude'
    )
    reopened = api.Project.load(output)
    reopened.analysis.calculate()
    reopened_experiment = reopened.experiments['d20']
    actual = restrict_to_included(reopened_experiment, reopened_experiment.data.intensity_calc)
    expected = restrict_to_included(experiment, experiment.data.intensity_calc)
    assert actual == pytest.approx(expected, rel=1e-6), (
        'Reopening preserves the fitted powder signal and its operative rows'
    )
