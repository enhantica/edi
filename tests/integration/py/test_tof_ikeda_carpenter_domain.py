"""The Ikeda-Carpenter domain is checked where serialized TOF data enters."""

from math import log

import edi
import pytest

from tests.fixtures.cif_import_cases import STRUCTURE, project_input


# The 60-degree bank makes wavelength equal to d. The measured grid ends at d = 3.
def storage_kappa(fraction):
    return 81.799 / (-log(fraction) * 3**2)


def interior_lorentzian(maximum):
    # H_L(d) = maximum - 80000 (d - 2.995)^2; both grid ends are 2 us below the vertex.
    center, curvature = 2.995, 80000
    return {
        'broad_lorentz_gamma_0': maximum - curvature * center**2,
        'broad_lorentz_gamma_1': 2 * curvature * center,
        'broad_lorentz_gamma_2': -curvature,
    }


OUTSIDE = (
    pytest.param({'broad_gauss_sigma_0': 0.099999**2}, id='sigma-below'),
    pytest.param({'broad_gauss_sigma_0': 8.000001**2}, id='sigma-above'),
    pytest.param({'broad_gauss_sigma_0': 0}, id='sigma-zero'),
    pytest.param({'broad_lorentz_gamma_0': -0.000001}, id='lorentzian-below'),
    pytest.param({'broad_lorentz_gamma_0': 4.000001}, id='lorentzian-above'),
    pytest.param(interior_lorentzian(5.5), id='lorentzian-interior-above'),
    pytest.param({'broad_lorentz_gamma_0': -0.9552}, id='lorentzian-near-tch-root'),
    pytest.param({'decay_beta_0': 1.999999}, id='slow-below'),
    pytest.param({'decay_beta_0': 5000.000001}, id='slow-above'),
    pytest.param({'decay_beta_0': 0.919999}, id='coincidence-below'),
    pytest.param({'decay_beta_0': 1.090001}, id='coincidence-above'),
    pytest.param(
        {'storage_kappa': storage_kappa(0.950001), 'decay_beta_0': 100.000001},
        id='storage-above-long-time-cap',
    ),
    pytest.param(
        {'storage_kappa': storage_kappa(0.999001), 'decay_beta_0': 100},
        id='storage-above-short-time-cap',
    ),
)
INSIDE = (
    {'broad_gauss_sigma_0': 0.1**2},
    {'broad_gauss_sigma_0': 8**2},
    {'broad_lorentz_gamma_0': 0},
    {'broad_lorentz_gamma_0': 4},
    interior_lorentzian(3.5),
    {'decay_beta_0': 2},
    {'decay_beta_0': 5000},
    {'decay_beta_0': 0.92},
    {'decay_beta_0': 1.09},
    {'storage_kappa': 0},
    {'storage_kappa': storage_kappa(0.949999), 'decay_beta_0': 100.000001},
    {'storage_kappa': storage_kappa(0.950001), 'decay_beta_0': 100},
    {'storage_kappa': storage_kappa(0.998999), 'decay_beta_0': 100},
    {'storage_kappa': storage_kappa(0.9816), 'decay_beta_0': 3.22},
)
GRID = tuple(range(2990, 3001))
MEASURED = (
    'loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n'
    + ''.join(f'{x} 12 1\n' for x in GRID)
)
GENERATED = (
    '_data_range.time_of_flight_min 2990\n'
    '_data_range.time_of_flight_max 3000\n'
    '_data_range.time_of_flight_step 1\n'
)
ROUTES = (
    'project-embedded',
    'project-generated',
    'project-linked',
    'factory-str-embedded',
    'factory-str-generated',
    'factory-path-embedded',
    'factory-path-generated',
    'collection-str-embedded',
    'collection-edi-path-embedded',
    'collection-cif-path-embedded',
)
DOMAIN_MESSAGE = r'(?is)ikeda.carpenter.*domain'


def declaration(overrides):
    peak = {
        'rise_alpha_0': 1,
        'rise_alpha_1': 0,
        'decay_beta_0': 10,
        'storage_kappa': 3,
        'broad_gauss_sigma_0': 1,
        'broad_gauss_sigma_1': 0,
        'broad_gauss_sigma_2': 0,
        'broad_gauss_size': 0,
        'broad_gauss_strain': 0,
        'broad_lorentz_gamma_0': 1,
        'broad_lorentz_gamma_1': 0,
        'broad_lorentz_gamma_2': 0,
        'broad_lorentz_size': 0,
        'broad_lorentz_strain': 0,
    }
    peak.update(overrides)
    return (
        """data_bank
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode time-of-flight
_instrument.setup_twotheta_bank 60
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0
_peak.type tof-ikeda-carpenter
_peak.cutoff_fwhm 8
"""
        + ''.join(f'_peak.{key} {number:.17g}\n' for key, number in peak.items())
        + """loop_
_linked_structure.structure_id
_linked_structure.scale
phase 1
"""
    )


def load(route, declaration_text, directory):
    directory.mkdir()
    if route == 'project-linked':
        path = directory / 'measurements.dat'
        path.write_text(''.join(f'{x} 12 1\n' for x in GRID), encoding='utf-8')
        text = declaration_text + f'_data_source.path "{path}"\n'
    elif route.endswith('-generated'):
        text = declaration_text + GENERATED
    else:
        text = declaration_text + MEASURED
    if route.startswith('project-'):
        source = project_input('experiment', text, directory, '.edi')
        return edi.Project.load(source).experiments[0]
    if route.startswith('factory-str'):
        return edi.ExperimentFactory.from_cif_str(text)
    path = directory / 'bank.edi'
    path.write_text(text, encoding='utf-8')
    if route.startswith('collection-'):
        project = edi.Project()
        project.experiments.clear()
        phase = edi.StructureFactory.from_cif_str(
            STRUCTURE.replace('data_witness', 'data_phase', 1)
        )
        project.structures.add(phase)
        if route.startswith('collection-str'):
            project.experiments.add_from_cif_str(text)
        elif route.startswith('collection-edi-path'):
            project.experiments.add_from_edi_path(path)
        else:
            project.experiments.add_from_cif_path(path)
        return project.experiments[0]
    return edi.ExperimentFactory.from_cif_path(path)


@pytest.mark.parametrize('route', ROUTES)
@pytest.mark.parametrize('overrides', OUTSIDE)
def test_ikeda_carpenter_readers_refuse_outside_the_domain(tmp_path, route, overrides):
    with pytest.raises((ValueError, RuntimeError), match=DOMAIN_MESSAGE):
        load(route, declaration(overrides), tmp_path / 'outside')


@pytest.mark.parametrize('route', ROUTES)
def test_ikeda_carpenter_readers_accept_domain_edges(tmp_path, route):
    for index, overrides in enumerate(INSIDE):
        experiment = load(route, declaration(overrides), tmp_path / str(index))
        assert experiment.name == 'bank', 'Each in-domain profile must load on this reader route'
