"""Generate ceria fit inputs from Balzar's original round-robin observations."""

from __future__ import annotations

import gzip
import hashlib
import json
from math import sqrt
from pathlib import Path

from tools.fullprof.ralf_to_xydata import read_ralf

HERE = Path(__file__).parent
REFERENCE = json.loads((HERE / 'source.json').read_text())
INSTRUMENT_WIDTHS = {
    'broad_gauss_u': '0.14',
    'broad_gauss_v': '-0.16',
    'broad_gauss_w': '0.11',
    'broad_lorentz_x': '0.04',
    'broad_lorentz_y': '0.005',
    'asym_fcj_sl': '0.035',
    'asym_fcj_dl': '0.035',
}
STRUCTURE = """\
data_ceria
_edi.schema_version 6
_cell.length_a 5.411()
_cell.length_b 5.411
_cell.length_c 5.411
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'F m -3 m'
_space_group.it_number 225

loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.multiplicity
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Ce Ce 0 0 0 a 4 1 0.3() Biso
O O .25 .25 .25 c 8 1 0.5() Biso
"""
ISOTROPIC = """\
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
_microstructure.size_gauss
_microstructure.size_lorentz
ceria isotropic none 0.25() 0.25()
"""
ELLIPSOID = """\
loop_
_microstructure.structure_id
_microstructure.size_model
_microstructure.strain_model
ceria shape none
loop_
_microstructure_shape.structure_id
_microstructure_shape.shape
_microstructure_shape.length_1
_microstructure_shape.size_tau
ceria ellipsoid 24() 1.2()
"""
HEADER = """\
data_d1a
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.beam_mode 'constant wavelength'
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_calculator.type crysta
_scattering_source.neutron_scattering_length sears1992
_instrument.setup_wavelength 1.91
_instrument.calib_twotheta_offset 0()
_peak_profile.function cwl_tch_pseudo_voigt_fcj
_peak_profile.cutoff_widths 60
"""
OBSERVATION_HEADER = """\
loop_
_data.two_theta
_data.intensity_meas
_data.intensity_meas_su
"""


def project_files(name):
    if name not in {'d1a-gaussian', 'd1a-annealed', 'd1a-isotropic', 'd1a-ellipsoid'}:
        beam, _, model = name.partition('-')
        if beam in {'birmingham', 'hrpd'} and model in {'annealed', 'isotropic', 'ellipsoid'}:
            return additional_project_files(beam, model)
        return {}
    standard = name in {'d1a-gaussian', 'd1a-annealed'}
    source = 'hewsh.xy' if standard else 'hewbr.xy'
    raw = source_bytes(source)
    identifiers = ISOTROPIC if name == 'd1a-isotropic' else ELLIPSOID
    free = '()' if standard else ''
    peaks = ''.join(
        f'_instrument_profile.{key} {value}{free}\n' for key, value in INSTRUMENT_WIDTHS.items()
    )
    experiment = (
        HEADER
        + peaks
        + f"""\

loop_
_linked_structure.structure_id
_linked_structure.scale
ceria 1()

_background.type polynomial
_background.origin 85
loop_
_background.id
_background.order
_background.coef
1 0 {'80' if standard else '180'}()
2 1 0()
3 2 0()
4 3 0()

"""
    )
    if not standard:
        experiment += identifiers + '\n'
    experiment += OBSERVATION_HEADER
    for line in raw.decode('ascii').splitlines()[2:]:
        if line.strip():
            axis, intensity = line.split()
            experiment += f'{axis} {intensity} {sqrt(max(float(intensity), 1)):.12g}\n'
    return {
        'project.edi': b'_edi.schema_version 3\n_metadata.name ceria-round-robin\n',
        'analysis/analysis.edi': b'_edi.schema_version 3\n_fitting_mode.type single\n',
        'structures/ceria.edi': STRUCTURE.encode(),
        'experiments/d1a.edi': experiment.encode(),
    }


def source_bytes(name):
    """Read an unmodified round-robin source, including its original line endings."""
    raw = gzip.decompress((HERE / f'{name}.gz').read_bytes())
    if hashlib.sha256(raw).hexdigest() != REFERENCE['sources'][name]['sha256']:
        raise ValueError(f'The fit input must contain the complete published {name}')
    return raw


BIRMINGHAM_WIDTHS = {
    'broad_gauss_u': '0.004',
    'broad_gauss_v': '-0.002',
    'broad_gauss_w': '0.002',
    'broad_lorentz_x': '0.01',
    'broad_lorentz_y': '0.02',
}
HRPD_WIDTHS = (
    'rise_alpha_1',
    'decay_beta_0',
    'decay_beta_1',
    'broad_gauss_sigma_0',
    'broad_gauss_sigma_1',
    'broad_gauss_sigma_2',
    'broad_lorentz_gamma_0',
    'broad_lorentz_gamma_1',
    'broad_lorentz_gamma_2',
)
HRPD_FREE_WIDTHS = {'broad_gauss_sigma_1', 'broad_gauss_sigma_2', 'broad_lorentz_gamma_1'}


def birmingham_rows(sharp):
    # Table 1 gives the exposure in seconds for each of the three angular ranges.
    for index, exposure in enumerate((20, 70, 80), 1):
        name = f'langf{"sh" if sharp else "br"}{index}.xy'
        rows = source_bytes(name).decode('ascii').splitlines()[2:]
        observations = [row for row in rows if not row.startswith(('Langford -', '---'))]
        for row in observations[int(index > 1) :]:
            angle, counts = row.split()
            intensity = float(counts)
            yield float(angle), intensity / exposure, sqrt(intensity) / exposure


def hrpd_rows(sharp):
    raw = source_bytes('daymsh.gs' if sharp else 'daymbr.gs').decode('ascii')
    bank_one = raw.split('BANK 2', 1)[0]
    points = read_ralf(bank_one)
    for (edge, intensity, sigma), (next_edge, _, _) in zip(points[:-1], points[1:], strict=True):
        if sigma > 0:
            width = (next_edge - edge) / 32
            yield edge / 32, intensity / width, sigma / width


def hrpd_instrument():
    """GSAS bank 1 calibration and profile-3 coefficients in native TOF units."""
    raw = source_bytes('isishrpd.ins').decode('ascii').splitlines()
    rows = {line[:12].strip(): line[12:].split() for line in raw}
    linear, quadratic, offset = rows['INS  1 ICONS']
    angle = rows['INS  1BNKPAR'][1]
    geometry = (
        f'_instrument.setup_twotheta_bank {angle}\n'
        f'_instrument.calib_d_to_tof_linear {linear}{{free}}\n'
        f'_instrument.calib_d_to_tof_quadratic {quadratic}\n'
        f'_instrument.calib_d_to_tof_offset {offset}\n'
    )
    alpha, beta_0, beta_1, _ = map(float, rows['INS  1PRCF 1'])
    sigma_1, sigma_2, _, gamma_1 = map(float, rows['INS  1PRCF 2'])
    profile = (alpha, beta_0, beta_1, 0, sigma_1, sigma_2, 0, gamma_1, 0)
    return geometry, tuple(f'{value:f}' for value in profile)


def additional_project_files(beam, model):
    standard = model == 'annealed'
    free = '()' if standard else ''
    if beam == 'birmingham':
        axis = 'two_theta'
        header = """\
_experiment_type.beam_mode 'constant wavelength'
_experiment_type.radiation_probe xray
_instrument.setup_wavelength 1.5406
_instrument.setup_wavelength_2 1.5444
_instrument.setup_wavelength_2_to_1_ratio 0.016
_instrument.setup_monochromator_twotheta 26.57
_instrument.calib_twotheta_offset 0()
_peak_profile.function cwl_tch_pseudo_voigt
_peak_profile.cutoff_widths 60
"""
        widths = BIRMINGHAM_WIDTHS.items()
        rows = birmingham_rows(standard)
        background = '20\n_background.x_max 150'
        baseline = 15
    else:
        axis = 'time_of_flight'
        geometry, coefficients = hrpd_instrument()
        header = f"""\
_experiment_type.beam_mode 'time-of-flight'
_experiment_type.radiation_probe neutron
_scattering_source.neutron_scattering_length sears1992
{geometry.format(free=free)}_peak_profile.function tof_jorgensen_von_dreele
_instrument_profile.rise_alpha_0 0
_peak_profile.cutoff_widths 12
"""
        widths = zip(HRPD_WIDTHS, coefficients, strict=True)
        rows = hrpd_rows(standard)
        background = '20000\n_background.x_max 120000'
        baseline = 60

    # Keep the published HRPD asymmetry and geometry while calibrating the core widths.
    free_widths = BIRMINGHAM_WIDTHS if beam == 'birmingham' else HRPD_FREE_WIDTHS
    peaks = ''.join(
        f'_instrument_profile.{key} {value}{free if key in free_widths else ""}\n'
        for key, value in widths
    )
    experiment = f"""\
data_{beam}
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_calculator.type crysta
{header}{peaks}
loop_
_linked_structure.structure_id
_linked_structure.scale
ceria 1()

_background.type chebyshev
_background.x_min {background}
loop_
_background.id
_background.order
_background.coef
1 0 {baseline}()
2 1 0()
3 2 0()
4 3 0()
5 4 0()
6 5 0()

"""
    if not standard:
        sample = ISOTROPIC if model == 'isotropic' else ELLIPSOID
        if beam == 'hrpd' and model == 'isotropic':
            # TOF size coefficients multiply d², unlike the angular coefficients.
            sample = sample.replace('0.25() 0.25()', '1600() 60()')
        experiment += sample
    experiment += f'\nloop_\n_data.{axis}\n_data.intensity_meas\n_data.intensity_meas_su\n'
    experiment += ''.join(f'{x:.12g} {y:.12g} {su:.12g}\n' for x, y, su in rows)
    return {
        'project.edi': b'_edi.schema_version 3\n_metadata.name ceria-round-robin\n',
        'analysis/analysis.edi': b'_edi.schema_version 3\n_fitting_mode.type single\n',
        'structures/ceria.edi': STRUCTURE.encode(),
        f'experiments/{beam}.edi': experiment.encode(),
    }
