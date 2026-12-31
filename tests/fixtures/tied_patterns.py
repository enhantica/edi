"""Two measured patterns of one phase, by hand: tied scales or backgrounds in a joint fit."""

import numpy as np

ANGLES = np.array([28, 28.4, 28.7, 29, 29.3, 29.6, 30])
PEAK = np.array([2, 9, 30, 50, 31, 9, 2.0])
FIRST, SECOND = PEAK + 5, 3 * PEAK + 11
SCHEMA = '_edi.schema_version 3\n'
IRON = f"""data_iron
{SCHEMA}_cell.length_a 4
_cell.length_b 4
_cell.length_c 4
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m "P m -3 m"
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.adp_type
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
Fe Fe a Biso 0 0 0 1 0.5
"""


def pattern(name, measured, value):
    rows = ''.join(f'{x} {y} 1\n' for x, y in zip(ANGLES, measured, strict=True))
    background = '1()' if value == '1()' else '0'
    return f"""data_{name}
{SCHEMA}_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.beam_mode "constant wavelength"
_peak_profile.function cwl_tch_pseudo_voigt
_peak_profile.cutoff_widths 20
_instrument_profile.broad_gauss_u 0
_instrument_profile.broad_gauss_v 0
_instrument_profile.broad_gauss_w 0.5
_instrument_profile.broad_lorentz_x 0
_instrument_profile.broad_lorentz_y 0
_instrument.setup_wavelength 2
_instrument.calib_twotheta_offset 0
_background.type line-segment
loop_
_background.id
_background.position
_background.intensity
left 28 {background}
right 30 {background}
loop_
_linked_structure.structure_id
_linked_structure.scale
iron {value}
loop_
_data.two_theta
_data.intensity_meas
_data.intensity_meas_su
{rows}"""


def tie(*names):
    text = 'loop_\n_alias.id\n_alias.parameter_unique_name\n'
    text += ''.join(f'a{i} a.{name}\nb{i} b.{name}\n' for i, name in enumerate(names))
    text += 'loop_\n_constraint.id\n_constraint.expression\n'
    return text + ''.join(f't{i} "b{i} = a{i}"\n' for i in range(len(names)))


SCALE = 'linked_structure.iron.scale'
POINTS = ('background.left.intensity', 'background.right.intensity')


TIES = {
    'scale': (tie(SCALE), [0]),
    'scale-in-shared-list': (
        f'loop_\n_parametric_fit_shared.parameter_unique_name\na.{SCALE}\n',
        [0],
    ),
    'background': (tie(*POINTS), [1, 2]),
    'all': (tie(SCALE, *POINTS), [0, 1, 2]),
    'none': ('', []),
}


def project_files(name):
    """The files of the project whose folder is named by its ties; 'unit' has every value at 1."""
    if name != 'unit' and name not in TIES:
        return {}
    analysis, value = ('', '1') if name == 'unit' else (TIES[name][0], '1()')
    files = {
        'project.edi': SCHEMA + '_metadata.name tied\n',
        'analysis/analysis.edi': SCHEMA + '_fitting_mode.type joint\n' + analysis,
        'structures/iron.edi': IRON,
        'experiments/a.edi': pattern('a', FIRST, value),
        'experiments/b.edi': pattern('b', SECOND, value),
    }
    return {path: text.encode() for path, text in files.items()}
