"""Generate D1A ceria fit inputs from the two original Balzar observations."""

from __future__ import annotations

import gzip
import hashlib
import json
from math import sqrt
from pathlib import Path

HERE = Path(__file__).parent
REFERENCE = json.loads((HERE / 'source.json').read_text())
INSTRUMENT_WIDTHS = {
    'broad_gauss_u': '0.14',
    'broad_gauss_v': '-0.16',
    'broad_gauss_w': '0.11',
    'broad_lorentz_x': '0.04',
    'broad_lorentz_y': '0.005',
    'asym_fcj_1': '0.035',
    'asym_fcj_2': '0.035',
}
STRUCTURE = """\
data_ceria
_edi.schema_version 5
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
_microstructure.broad_gauss_size
_microstructure.broad_lorentz_size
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
_edi.schema_version 5
_experiment_type.sample_form powder
_experiment_type.beam_mode 'constant wavelength'
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_calculator.type crysta
_scattering_source.neutron_scattering_length sears1992
_instrument.setup_wavelength 1.91
_instrument.calib_twotheta_offset 0()
_peak.type cwl-tch-pseudo-voigt-fcj
_peak.cutoff_fwhm 60
"""
OBSERVATION_HEADER = """\
loop_
_data.two_theta
_data.intensity_meas
_data.intensity_meas_su
"""


def project_files(name):
    if name not in {'d1a-gaussian', 'd1a-annealed', 'd1a-isotropic', 'd1a-ellipsoid'}:
        return {}
    standard = name in {'d1a-gaussian', 'd1a-annealed'}
    source = 'hewsh.xy' if standard else 'hewbr.xy'
    raw = gzip.decompress((HERE / f'{source}.gz').read_bytes())
    if hashlib.sha256(raw).hexdigest() != REFERENCE['sources'][source]['sha256']:
        raise ValueError(f'The fit input must contain the complete published {source}')
    identifiers = ISOTROPIC if name == 'd1a-isotropic' else ELLIPSOID
    free = '()' if standard else ''
    peaks = ''.join(f'_peak.{key} {value}{free}\n' for key, value in INSTRUMENT_WIDTHS.items())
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
