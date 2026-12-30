# SPDX-License-Identifier: BSD-3-Clause
"""Hand-written TOF bank projects whose detector identities survive permutation."""

SCHEMA = '_edi.schema_version 3\n'
TYPE = """_experiment_type.sample_form powder
_experiment_type.beam_mode 'time-of-flight'
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
"""
PHASE = f"""data_silicon
{SCHEMA}_cell.length_a 3
_cell.length_b 3
_cell.length_c 3
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m 'P m -3 m'
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.wyckoff_letter
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
Si Si 0 0 0 a 1 0 Biso
"""
WIDTHS = """_peak.type tof-pseudo-voigt
_peak.broad_gauss_sigma_0 100
_peak.broad_gauss_sigma_1 0
_peak.broad_gauss_sigma_2 0
_peak.broad_lorentz_gamma_0 3
_peak.broad_lorentz_gamma_1 0
_peak.broad_lorentz_gamma_2 0
_peak.cutoff_fwhm 8
"""


def block(name, angle, difc, *, dataset='pulse', data=None):
    text = f'data_{name}\n{SCHEMA}_edi.dataset_id {dataset}\n{TYPE}{WIDTHS}'
    if angle is not None:
        text += f'_instrument.setup_twotheta_bank {angle}\n'
    if difc is not None:
        text += f'_instrument.calib_d_to_tof_linear {difc}\n'
    text += '_instrument.calib_d_to_tof_offset 0\n'
    text += '_background.type polynomial\n_background.origin 3000\n'
    text += 'loop_\n_background.id\n_background.order\n_background.coef\nconstant 0 5()\n'
    if data is None:
        data = inline([(2000, 90, 2), (2040, 100, 3), (2080, 110, 4)])
    return text + data + '\n'


def inline(rows):
    return (
        'loop_\n_data.time_of_flight\n_data.intensity_meas\n_data.intensity_meas_su\n'
        + ''.join(f'{x} {y} {su}\n' for x, y, su in rows)
    )


def fit_bank(name, *, high):
    # The first silicon reflection is at 3 Å. Different calibrated TOF axes put
    # it at 3000 and 6000 μs. Distinct peak heights and backgrounds break exchange symmetry.
    difc = 2000 if high else 1000
    peak = [0, 1, 2, 5, 14, 33, 54, 80, 57, 34, 15, 6, 2, 1, 0]
    mean = 19 if high else 8
    rows = [
        (3 * difc + (i - 7) * 10, mean + (2 if high else 1) * y, 2 + i % 3)
        for i, y in enumerate(peak)
    ]
    text = block(name, 150 if high else 50, difc, data=inline(rows))
    return text + (
        'loop_\n_linked_structure.structure_id\n_linked_structure.scale\n'
        f'silicon {"0.8()" if high else "0.4()"}\n'
    )


CHI_SQUARE_LIMIT = 1e-8


def project_files(name):
    """The independently authored pairs permute identical bank blocks."""
    return {path: text.encode('ascii') for path, text in project_text(name).items()}


def project_text(name):
    if name not in {'bank-low-first', 'bank-high-first', 'bank-order-scan'}:
        return {}
    if name == 'bank-order-scan':
        return {
            'project.edi': SCHEMA,
            'structures/silicon.edi': PHASE,
            'experiments/bank.edi': fit_bank('bank', high=False).replace(
                '_edi.dataset_id pulse\n', ''
            ),
            'analysis/analysis.edi': SCHEMA
            + (
                '_fitting_mode.type independent\n_sequential_fit.data_dir scan\n'
                "_sequential_fit.file_pattern '*.xye'\n_minimizer.max_iterations 15\n"
            ),
            **{
                f'scan/pulse_{number}.xye': f'# tth {angle}deg, DIFC 1000\n'
                + ''.join(
                    f'{3000 + (i - 5) * 10} {y + number} 2\n'
                    for i, y in enumerate([10, 11, 12, 16, 22, 38, 22, 16, 12, 11, 10])
                )
                for number, angle in ((10, 150), (2, 50))
            },
        }
    banks = [fit_bank('bank2', high=False), fit_bank('bank10', high=True)]
    if name == 'bank-high-first':
        banks.reverse()
    return {
        'project.edi': SCHEMA,
        'structures/silicon.edi': PHASE,
        'experiments/powder.edi': '\n'.join(banks),
        'analysis/analysis.edi': SCHEMA
        + (
            '_fitting_mode.type joint\n_minimizer.max_iterations 60\n'
            f'_minimizer.chi_square_tolerance {CHI_SQUARE_LIMIT}\n'
            'loop_\n_alias.id\n_alias.parameter_unique_name\n'
            'rear bank10.linked_structure.silicon.scale\n'
            'front bank2.linked_structure.silicon.scale\n'
            'loop_\n_constraint.id\n_constraint.expression\n'
            'tied "rear = 2 * front"\n'
        ),
    }


def write_project(parent, name):
    path = parent / name
    for relative, content in project_files(name).items():
        target = path / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
    return path
