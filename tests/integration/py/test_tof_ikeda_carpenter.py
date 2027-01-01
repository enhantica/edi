"""Use the fixed FullProf Si SEPD model to check edi TOF profile selection."""

from pathlib import Path

import edi
import numpy as np
import pytest
from edi import verification

from tools.checks.cli_projects import CLI_DIR, ci_projects, loaded_settings, registry

ROOT = Path(__file__).resolve().parents[3]
CASE = 'pd-neut-tof_si-sepd_ikeda-carpenter'
IKEDA_CARPENTER = 'tof_ikeda_carpenter'
JVD = 'tof_jorgensen_von_dreele'
KAPPA = 75.321373
ZERO_SHIFT = -5.18082


@pytest.fixture(scope='module')
def fullprof():
    reference = ROOT / 'knowledge/verification/fullprof' / CASE
    axis, bragg = verification.load_fullprof_calc_profile(
        CASE, 'arg_si_ic.prf', 'arg_si_ic.bac', ZERO_SHIFT
    )
    header, values = (reference / 'arg_si_ic.bac').read_text(encoding='utf-8').split('\n', 1)
    start, step = map(float, header.split()[:2])
    background = np.fromstring(values, sep=' ')
    aligned = np.interp(axis, start + ZERO_SHIFT + step * np.arange(background.size), background)
    return axis, bragg + aligned, aligned


def project_at_sepd_settings(axis, background, *, kappa=KAPPA):
    # The parameters are from the fixed FullProf verification PCR. FullProf's 8/192
    # occupancy notation represents a fully occupied 8a site in the declared setting.
    project = edi.Project()
    project.structure = edi.StructureFactory.from_dict({
        'name': 'si',
        'space_group': {'name_h_m': 'F d -3 m', 'coord_system_code': '2'},
        'cell': {'length_a': 5.426329},
        'atom_sites': [
            {
                'id': 'Si',
                'type_symbol': 'Si',
                'wyckoff_letter': 'a',
                'fract': (0.125, 0.125, 0.125),
                'adp_iso': 0.45205,
            }
        ],
    })
    anchors = '\n'.join(
        f'{index} {x} {y}'
        for index, (x, y) in enumerate(zip(axis, background, strict=True), start=1)
    )
    project.experiment = edi.ExperimentFactory.from_cif_str(f"""data_sepd
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.beam_mode time-of-flight
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_peak_profile.function {IKEDA_CARPENTER}
_instrument_profile.rise_alpha_0 0
_instrument_profile.rise_alpha_1 .879
_instrument_profile.decay_beta_0 21.668488
_instrument_profile.storage_kappa {kappa}
_instrument_profile.broad_gauss_sigma_0 8.4088
_instrument_profile.broad_gauss_sigma_1 33.0362
_instrument_profile.broad_gauss_sigma_2 0
_instrument_profile.broad_lorentz_gamma_0 0
_instrument_profile.broad_lorentz_gamma_1 2.6035
_instrument_profile.broad_lorentz_gamma_2 0
_peak_profile.cutoff_widths 8.2
_instrument.setup_twotheta_bank 144.845
_instrument.calib_d_to_tof_offset {ZERO_SHIFT}
_instrument.calib_d_to_tof_linear 7476.91016
_instrument.calib_d_to_tof_quadratic -1.54
_instrument.calib_d_to_tof_reciprocal 0
_absorption.type cylinder
_absorption.abscor1 .00336
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
_microstructure.size_gauss
_microstructure.strain_gauss
_microstructure.size_lorentz
_microstructure.strain_lorentz
si none none 0 0 0 0
loop_
_linked_structure.structure_id
_linked_structure.scale
si 392.032
_background.type line-segment
loop_
_background.id
_background.position
_background.intensity
{anchors}
""")
    ones = np.ones_like(axis).tolist()
    project.experiment.data = edi.PdTofData(
        time_of_flight=axis.tolist(), intensity_meas=ones, intensity_meas_su=ones
    )
    return project


def calculate(project):
    project.analysis.calculate()
    return np.asarray(project.experiment.data.intensity_calc)


def assert_fullprof_agreement(reference, calculated):
    metrics = verification.pattern_closeness(reference, calculated)
    # Same metrics as the Si JvD verification page. The FullProf PCR also applies
    # powder extinction. A FullProf run with that term zero changes the RMS by 1.35%.
    assert metrics.profile_difference_percent < 3.0, (
        f'Si SEPD Icalc must match FullProf to 3% relative RMS: {metrics}'
    )
    assert metrics.max_deviation_percent < 2.5, (
        f'Si SEPD must match FullProf to 2.5% of its peak intensity at every point: {metrics}'
    )
    assert 0.97 < metrics.intensity_ratio < 1.03, (
        f'Si SEPD integrated intensity must match FullProf to 3%: {metrics}'
    )


def test_ikeda_carpenter_matches_fullprof_on_the_sepd_grid(fullprof):
    axis, reference, background = fullprof
    project = project_at_sepd_settings(axis, background)
    assert_fullprof_agreement(reference, calculate(project))


def test_declared_ikeda_carpenter_round_trips_and_selects_its_calculation(fullprof, tmp_path):
    axis, reference, background = fullprof
    inside = (axis >= 23200) & (axis < 23700)
    axis, reference, background = axis[inside], reference[inside], background[inside]
    project = project_at_sepd_settings(axis, background)
    folder = tmp_path / 'sepd'
    project.save_as(folder)

    ic_settings = loaded_settings(folder)
    assert IKEDA_CARPENTER in ic_settings, (
        'The declared Ikeda-Carpenter profile must survive saving and reopening a project'
    )
    reopened = edi.Project.load(folder)
    assert reopened.experiment.instrument_profile.storage_kappa.value == pytest.approx(KAPPA), (
        'The FullProf storage coefficient must survive saving and reopening a project'
    )
    ic_pattern = calculate(reopened)
    assert_fullprof_agreement(reference, ic_pattern)

    experiment = folder / 'experiments' / 'sepd.edi'
    declaration = experiment.read_text(encoding='utf-8')
    experiment.write_text(
        declaration.replace(IKEDA_CARPENTER, JVD).replace(
            '_instrument_profile.storage_kappa', '_instrument_profile.decay_beta_1'
        ),
        encoding='utf-8',
    )
    jvd_settings = loaded_settings(folder)
    assert JVD in jvd_settings, 'The same saved experiment must reopen with the JvD declaration'
    shared = ('rise_alpha_0', 'rise_alpha_1', 'decay_beta_0')
    assert all(ic_settings[key] == jvd_settings[key] for key in shared), (
        'Switching the declaration must preserve the shared pulse coefficients'
    )
    comparison = edi.Project.load(folder)
    assert (
        comparison.experiment.instrument_profile.decay_beta_1.value
        == reopened.experiment.instrument_profile.storage_kappa.value
    ), 'The profile-specific fourth slots must carry the same numeric input for the comparison'
    alternate = verification.pattern_closeness(ic_pattern, calculate(comparison))
    assert alternate.profile_difference_percent > 3.0, (
        'Changing only the profile declaration must change the Si SEPD calculation by over 3% '
        f'relative RMS: {alternate}'
    )


def test_ikeda_carpenter_zero_storage_matches_fullprof_limit(fullprof):
    axis, _, background = fullprof
    sample = ROOT / 'tests/fixtures/ikeda_carpenter/sepd_zero_storage.tsv'
    grid, limit = np.loadtxt(sample, unpack=True)
    sample_indices = np.searchsorted(axis, grid)
    np.testing.assert_array_equal(
        axis[sample_indices], grid, err_msg='The limit sample must use the vendored FullProf grid'
    )
    # R underflows to zero for the FullProf fixture at both measured peak wavelengths.
    project = project_at_sepd_settings(axis, background, kappa=0)
    assert_fullprof_agreement(limit, calculate(project)[sample_indices])


@pytest.mark.live_examples('The release registry runs this shipped project.')
def test_ikeda_carpenter_cli_project_is_in_the_ci_registry():
    assert CASE in ci_projects(registry(ROOT)), (
        'The Si SEPD Ikeda-Carpenter CLI project must run in CI and pixi verify'
    )
    assert (ROOT / CLI_DIR / CASE / 'expected.json').is_file(), (
        'The executing Si SEPD CLI project must have committed regression pins'
    )
