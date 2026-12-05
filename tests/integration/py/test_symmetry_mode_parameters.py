"""Nonzero amplitudes in the published CoSiO basis cross the normal model boundary."""

import importlib
import math
from pathlib import Path

import pytest

from tests.fixtures.magnetic_pnma import reference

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
