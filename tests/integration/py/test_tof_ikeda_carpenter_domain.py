"""The Ikeda-Carpenter domain is checked where serialized TOF data enters."""

from math import log

import edi
import pytest

from tests.fixtures.cif_import_cases import STRUCTURE, columns, native_value, project_input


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
        'broad_lorentz_gamma_0': 1,
        'broad_lorentz_gamma_1': 0,
        'broad_lorentz_gamma_2': 0,
    }
    peak.update(overrides)
    return (
        """data_bank
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode time-of-flight
_instrument.setup_twotheta_bank 60
_instrument.calib_d_to_tof_offset 0
_instrument.calib_d_to_tof_linear 1000
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_reciprocal 0
_peak_profile.function tof_ikeda_carpenter
_peak_profile.cutoff_widths 8
"""
        + ''.join(f'_instrument_profile.{key} {number:.17g}\n' for key, number in peak.items())
        + """loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
_microstructure.size_gauss
_microstructure.strain_gauss
_microstructure.size_lorentz
_microstructure.strain_lorentz
phase none none 0 0 0 0
loop_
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


def native_phase_profile_input(directory, override, special_variance=None):
    bank = declaration({}).removesuffix('phase 1\n')
    bank += f'_linked_structure.fixed_peak_profile\nphase 1 .\nsecond 1 "{override}"\n'
    if special_variance is not None:
        bank += f"""loop_
_special_reflection.structure_id
_special_reflection.index_h
_special_reflection.index_k
_special_reflection.index_l
_special_reflection.broad_gauss_sigma_0
second 1 0 0 {special_variance}
"""
    source = project_input('experiment', bank + MEASURED, directory, '.edi')
    phase = source / 'structures/phase.edi'
    second = phase.read_text().replace('data_phase\n', 'data_second\n', 1)
    if special_variance is not None:
        # (100) of the second phase lies at 2995 us under the fixture's calibration.
        second = second.replace('_cell.length_a 4.1\n', '_cell.length_a 2.995\n', 1)
    (phase.parent / 'second.edi').write_text(second)
    return source


def native_phase_width_project(directory, sigma_0):
    source = native_phase_profile_input(directory, 'broad_gauss_sigma_0=16')
    saved = directory / 'native'
    experiment = assert_saved_phase_profile(
        edi.Project.load(source), saved, 'broad_gauss_sigma_0=16'
    )
    if sigma_0 != 16:
        experiment.write_text(
            experiment.read_text().replace(
                'broad_gauss_sigma_0=16', f'broad_gauss_sigma_0={sigma_0}'
            )
        )
    return saved


def assert_saved_phase_profile(project, destination, override):
    bank = project.experiments[0]
    assert len(bank.linked_structures) == 2, 'The domain witness has two linked phases'
    instrument = bank.instrument_profile
    assert (instrument.rise_alpha_0.value, instrument.rise_alpha_1.value) == (1, 0), (
        'The loaded time constants must give a fast time of one microsecond throughout the grid'
    )
    assert instrument.broad_gauss_sigma_0.value == 1, (
        'The shared variance stays at the admitted one-square-microsecond value'
    )

    project.save_as(destination)
    (experiment,) = (destination / 'experiments').glob('*.edi')
    saved = columns(experiment.read_text())
    fixed_by_phase = dict(
        zip(
            map(native_value, saved['_linked_structure_structure_id']),
            map(native_value, saved['_linked_structure_fixed_peak_profile']),
            strict=True,
        )
    )
    assert fixed_by_phase == {'phase': '.', 'second': override}, (
        'The native save must keep the fixed coefficient exclusively on the second phase'
    )
    return experiment


def fullprof_phase_width_project(directory, sigma_0, *, special_variance=None):
    # Npr 13 with two fixed phases. Ins=10 reads x/y/sigma rows.
    header = """COMM Two fixed Ikeda-Carpenter phases
!Job Npr Nph Nba Nex Nsc Nor Dum Iwg Ilo Ias Res Ste Nre Cry Uni Cor Opt Aut
-1 13 2 0 0 0 0 0 0 0 0 0 0 0 0 1 0 0 1
!Ipr Ppl Ioc Mat Pcr Ls1 Ls2 Ls3 NLI Prf Ins Rpa Sym Hkl Fou Sho Ana
0 0 0 0 0 0 0 0 0 0 10 0 0 0 0 0 0
! Bkpos Wdt Iabscor
2990 8 2
! NCY Eps R_at R_an R_pr R_gl TOF-min Step TOF-max
1 0.05 1 1 1 1 2990 1 3000
"""
    if special_variance is not None:
        # NPATT form carries the Nsp_Ref count on each phase's contribution to its bank.
        header = """COMM Two fixed Ikeda-Carpenter phases
NPATT 1 1
W_PAT 1
!Nph Dum Ias Nre Cry Opt Aut
2 0 0 0 0 0 1
!Job Npr Nba Nex Nsc Nor Iwg Ilo Res Ste Uni Cor Anm Int
-1 13 0 0 0 0 0 0 0 0 1 0 0 0
!File names of data(patterns) files
phase-width.dat
!Mat Pcr NLI Rpa Sym Sho
0 0 0 0 0 0
!Ipr Ppl Ioc Ls1 Ls2 Ls3 Prf Ins Hkl Fou Ana
0 0 0 0 0 0 0 10 0 0 0
! Bkpos Wdt Iabscor
2990 8 2
! NCY Eps R_at R_an R_pr R_gl
1 0.05 1 1 1 1
! TOF-min Step TOF-max
2990 1 3000
"""
    header += """0 ! Number of refined parameters
! Zero Code Dtt1 Code Dtt2 Code Dtt_1overd Code 2ThetaBank
0 0 1000 0 0 0 0 0 60
! Background coefficients and codes
0 0 0 0 0 0
0 0 0 0 0 0
"""
    phase = """! Data for PHASE number: {number}
{name}
{flags}P 1
! Atom Typ X Y Z Biso Occ In Fin N_t Spc /Codes
Si Si 0 0 0 0 1 0 0 0 0
0 0 0 0 0
! Profile Parameters for Pattern # 1 ----> Phase # {number}
! Scale Extinc Bov Str1 Str2 Str3 Strain-Mode
1 0 0 0 0 0 0
0 0 0 0 0 0
! Sigma-2 Sigma-1 Sigma-0 Sigma-Q Iso-GStrain Iso-GSize Ani-LSize Size-Model
0 0 {sigma_0} 0 0 0 0 0
0 0 0 0 0 0 0
! Gamma-2 Gamma-1 Gamma-0 Iso-LorStrain Iso-LorSize
0 0 1 0 0
0 0 0 0 0
! a b c alpha beta gamma
{cell_a} 4.1 4.1 90 90 90
0 0 0 0 0 0
! Pref1 Pref2 alph0 beta0 alph1 Kappa alphQ betaQ
0 0 {fast_time} 10 0 3 0 0
0 0 0 0 0 0 0 0
0 0 0 0 ABS: ABSCOR1 ABSCOR2
"""

    def phase_text(number, name, variance):
        has_special = special_variance is not None and number == 2
        flags = """!Nat Dis Ang Pr1 Pr2 Pr3 Jbt Irf Isy Str Furth ATZ Nvk Npr More
1 0 0 0 0 1 0 0 0 0 0 28.085 0 13 0
"""
        if special_variance is not None:
            flags = f"""!Nat Dis Ang Jbt Isy Str Furth ATZ Nvk More
1 0 0 0 0 0 0 28.085 0 0
!Contributions (0/1) of this phase to the pattern
1
!Irf Npr Jtyp Nsp_Ref Ph_Shift
0 13 0 {int(has_special)} 0
! Pr1 Pr2 Pr3 Brind. Rmua Rmub Rmuc
0 0 1 1 0 0 0
"""
        text = phase.format(
            number=number,
            name=name,
            flags=flags,
            sigma_0=variance,
            cell_a=2.995 if has_special else 4.1,
            fast_time=2 if has_special else 1,
        )
        if has_special:
            text += f'1 0 0 0 {special_variance} 0 0 0 0 0 0 0 0 0\n'
        return text

    source = directory / 'phase-width.pcr'
    source.write_text(
        header
        + phase_text(1, 'phase', 1)
        + phase_text(2, 'second', sigma_0)
        + '! TOF range to plot\n2990 3000 1\n'
    )
    source.with_suffix('.dat').write_text(''.join(f'{x} 12 1\n' for x in GRID))
    return source


@pytest.mark.parametrize('route', ['fullprof', 'native'])
@pytest.mark.parametrize(
    ('sigma_0', 'refuses'),
    [pytest.param(16, False, id='inside'), pytest.param(81, True, id='outside')],
)
def test_ikeda_carpenter_load_checks_fixed_phase_width(tmp_path, route, sigma_0, refuses):
    # ADR-0145 caps sigma/tau at 8. At tau=1 the fixed phase ratios are sqrt(16)=4 and sqrt(81)=9.
    write = fullprof_phase_width_project if route == 'fullprof' else native_phase_width_project
    source = write(tmp_path, sigma_0)
    if refuses:
        with pytest.raises((ValueError, RuntimeError), match=DOMAIN_MESSAGE):
            edi.Project.load(source)
    else:
        project = edi.Project.load(source)
        assert_saved_phase_profile(project, tmp_path / 'saved', f'broad_gauss_sigma_0={sigma_0}')


@pytest.mark.parametrize('route', ['fullprof', 'native'])
@pytest.mark.parametrize(
    ('variance', 'refuses'),
    [pytest.param(80, False, id='inside'), pytest.param(323, True, id='outside')],
)
def test_ikeda_carpenter_special_uses_its_phase_profile(tmp_path, route, variance, refuses):
    # ADR-0145 caps sigma/tau at 8. This phase has tau=2, so the ratios are 4.5 and 9.
    if route == 'fullprof':
        source = fullprof_phase_width_project(tmp_path, 1, special_variance=variance)
    else:
        source = native_phase_profile_input(tmp_path, 'rise_alpha_0=2', variance)
    if refuses:
        with pytest.raises(
            (ValueError, RuntimeError), match=r'(?is)ikeda.carpenter.*sigma/tau is 9\b.*domain'
        ):
            edi.Project.load(source)
    else:
        project = edi.Project.load(source)
        saved = assert_saved_phase_profile(project, tmp_path / 'saved', 'rise_alpha_0=2')
        rows = columns(saved.read_text())
        assert list(map(native_value, rows['_special_reflection_structure_id'])) == ['second'], (
            'The special reflection must remain linked to the phase whose fast time it uses'
        )
        assert list(map(float, rows['_special_reflection_broad_gauss_sigma_0'])) == [variance], (
            'The admitted special reflection retains its entire Gaussian variance increment'
        )
