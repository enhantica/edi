"""Refusals shared by the powder project formats."""

import re
import shutil
from pathlib import Path

import pytest

from tests.fixtures.project_exports import powder, surface

ROOT = Path(__file__).resolve().parents[3]
PROGRAMS = ('GSAS-II', 'TOPAS', 'MAUD', 'Jana2020')


@pytest.mark.parametrize('program', PROGRAMS)
@pytest.mark.parametrize(
    'case',
    [
        'sc-neut-cwl_tb2ti2o7-heidi_basic',
        'sc-neut-cwl_tb2ti2o7-heidi_isotropic-extinction',
    ],
    ids=['single-crystal', 'single-crystal-with-extinction'],
)
def test_powder_export_refuses_single_crystal_models(tmp_path, program, case):
    source = tmp_path / 'source'
    shutil.copytree(ROOT / 'tests/fixtures/projects' / case / 'project', source)
    surface.refusal(source, tmp_path / 'out', program, r'(?i)single.crystal|extinction')


@pytest.mark.parametrize('program', PROGRAMS)
def test_powder_export_names_preferred_orientation(tmp_path, program):
    orientation = """
loop_
_preferred_orientation.structure_id
_preferred_orientation.march_r
_preferred_orientation.index_h
_preferred_orientation.index_k
_preferred_orientation.index_l
_preferred_orientation.march_random_fract
salt 0.8 1 0 0 0.15
"""
    mode = 'xray' if program == 'MAUD' else 'neutron'
    overrides = {
        '_instrument_profile.broad_lorentz_x': 0,
        '_instrument_profile.broad_lorentz_y': 0,
    }
    if program == 'MAUD':
        overrides['_instrument.setup_polarization_coefficient'] = 0.5
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(mode, sections=orientation, overrides=overrides),
    )
    surface.refusal(source, tmp_path / 'out', program, r'(?i)preferred.orientation|texture|march')


@pytest.mark.parametrize('program', ['GSAS-II', 'TOPAS', 'Jana2020'])
def test_neutron_export_names_custom_scattering_lengths(tmp_path, program):
    source = powder.write_project(tmp_path / 'source')
    path = source / 'structures/salt.edi'
    with path.open('a') as stream:
        stream.write(
            '\nloop_\n_scattering_length.type_symbol\n_scattering_length.length_fm\nNa 6.42\n'
        )
    surface.refusal(source, tmp_path / 'out', program, r'(?i)scattering.length|custom.scattering')


@pytest.mark.parametrize('method', ['le_bail', 'pawley'])
def test_maud_names_extracted_intensities(tmp_path, method):
    overrides = {
        '_instrument_profile.broad_lorentz_x': 0,
        '_instrument_profile.broad_lorentz_y': 0,
        '_instrument.setup_polarization_coefficient': 0.5,
    }
    source = powder.write_project(
        tmp_path / 'source',
        'xray',
        experiment=powder.experiment_text('xray', overrides=overrides),
        structure=powder.phase_text(extras=f'_structure.calc_method {method}'),
    )
    surface.refusal(source, tmp_path / 'out', 'MAUD', '(?i)' + method.replace('_', r'[\s_-]+'))


@pytest.mark.parametrize(('program', 'mode'), [('GSAS-II', 'neutron'), ('MAUD', 'xray')])
def test_volume_scaled_exports_refuse_a_tie_to_a_moving_scale(tmp_path, program, mode):
    overrides = {
        '_instrument.setup_polarization_coefficient': 0.5 if mode == 'xray' else None,
        '_instrument_profile.broad_lorentz_x': 0,
        '_instrument_profile.broad_lorentz_y': 0,
    }
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(
            mode, links='salt 0.01()\nsecond 0.02()', overrides=overrides
        ),
        structure=powder.phase_text(cell_a='5.6402()'),
    )
    (source / 'structures/second.edi').write_text(powder.phase_text('second'))
    surface.constrain(
        source,
        'bank.linked_structure.salt.scale',
        'bank.linked_structure.second.scale',
        'target = 0.5 * source',
    )
    surface.refusal(
        source, tmp_path / 'out', program, r'(?i)scale.*(cell|volume)|(cell|volume).*scale'
    )


def test_maud_refuses_a_free_instrument_size_width_shared_by_two_phases(tmp_path):
    experiment = powder.experiment_text(
        'xray',
        links='salt 0.01()\nsecond 0.02()',
        overrides={
            '_instrument.setup_polarization_coefficient': 0.5,
            '_instrument_profile.broad_lorentz_x': 0,
            '_instrument_profile.broad_lorentz_y': '0.05()',
        },
    )
    source = powder.write_project(tmp_path / 'source', 'xray', experiment=experiment)
    (source / 'structures/second.edi').write_text(powder.phase_text('second'))
    surface.refusal(source, tmp_path / 'out', 'MAUD', r'(?i)lorentz|1/cos|size')


@pytest.mark.parametrize('coefficient', ['0()', '0.001'], ids=['free-zero', 'held-nonzero'])
def test_maud_refuses_nontrivial_peak_asymmetry(tmp_path, coefficient):
    experiment = powder.experiment_text(
        'xray',
        overrides={
            '_peak_profile.function': 'cwl_pseudo_voigt_berar_baldinozzi',
            '_peak_profile.mixing_eta_0': 0.5,
            '_instrument.setup_polarization_coefficient': 0.5,
            '_instrument_profile.broad_lorentz_x': None,
            '_instrument_profile.broad_lorentz_y': None,
            '_instrument_profile.broad_lorentz_z': None,
            '_instrument_profile.asym_bb_a0': coefficient,
            '_instrument_profile.asym_bb_a1': 0,
            '_instrument_profile.asym_bb_b0': 0,
            '_instrument_profile.asym_bb_b1': 0,
            '_instrument_profile.asym_bb_limit': 160,
        },
    )
    source = powder.write_project(tmp_path / 'source', 'xray', experiment=experiment)
    surface.refusal(source, tmp_path / 'out', 'MAUD', r'(?i)asymmetry|B.rar|Baldinozzi')


def test_maud_names_anisotropic_adps(tmp_path):
    structure = powder.phase_text().replace(' Uiso', ' Uani', 1)
    structure += (
        '\nloop_\n_atom_site_aniso.id\n'
        + ''.join(
            f'_atom_site_aniso.adp_{index}\n' for index in ('11', '22', '33', '12', '13', '23')
        )
        + 'Na1 0.02 0.02 0.02 0 0 0\n'
    )
    experiment = powder.experiment_text(
        'xray',
        overrides={
            '_instrument.setup_polarization_coefficient': 0.5,
            '_instrument_profile.broad_lorentz_x': 0,
            '_instrument_profile.broad_lorentz_y': 0,
        },
    )
    source = powder.write_project(
        tmp_path / 'source', 'xray', experiment=experiment, structure=structure
    )
    surface.refusal(
        source, tmp_path / 'out', 'MAUD', r'(?i)Uij|Uani|anisotropic.*(ADP|displacement)'
    )


@pytest.mark.parametrize('program', ['TOPAS', 'MAUD'])
def test_text_export_refuses_an_adjustable_wavelength(tmp_path, program):
    experiment = powder.experiment_text(
        'xray',
        overrides={
            '_instrument.setup_wavelength': '1.54056()',
            '_scattering_source.xray_dispersion': 'none',
            '_instrument.setup_polarization_coefficient': 0.5,
            '_instrument_profile.broad_lorentz_x': 0,
            '_instrument_profile.broad_lorentz_y': 0,
        },
    )
    source = powder.write_project(tmp_path / 'source', 'xray', experiment=experiment)
    surface.refusal(source, tmp_path / 'out', program, r'(?i)wavelength')

    if program == 'TOPAS':
        fixed = surface.export(source, tmp_path / 'fixed', program, 'project.inp', fixed=True)
        wavelength = re.search(
            r'(?mi)^\s*la\s+\S+\s+lo\s+(?:!\s*[a-z_]\w*\s+)?([0-9.]+)\s+lh\b',
            fixed.read_text(),
        )
        assert wavelength and float(wavelength[1]) == pytest.approx(1.54056, rel=1e-6), (
            'Fixed TOPAS export writes the original wavelength as a held literal'
        )


@pytest.mark.parametrize('program', ['TOPAS', 'MAUD', 'Jana2020'])
def test_text_export_refuses_sample_transparency(tmp_path, program):
    mode = 'xray' if program == 'MAUD' else 'neutron'
    overrides = {
        '_instrument.calib_sample_transparency': 0.02,
        '_instrument.setup_polarization_coefficient': 0.5 if mode == 'xray' else None,
        '_instrument_profile.broad_lorentz_x': 0,
        '_instrument_profile.broad_lorentz_y': 0,
    }
    source = powder.write_project(
        tmp_path / 'source',
        mode,
        experiment=powder.experiment_text(mode, overrides=overrides),
    )
    surface.refusal(source, tmp_path / 'out', program, r'(?i)transparen')
