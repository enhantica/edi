"""Small powder jobs written from the native schema and the export seam table."""

import math

CELL = 5.6402
ATOMS = (
    ('Na1', 'Na', 0.0, 1.1 / (8 * math.pi**2)),
    ('Cl1', 'Cl', 0.5, 0.9 / (8 * math.pi**2)),
)
SCALE = 0.4
CW_WIDTHS = {'u': 0.1, 'v': -0.02, 'w': 0.04, 'x': 0.05, 'y': 0.03, 'z': 0.0}
TOF_WIDTHS = {
    'rise_alpha_0': 0,
    'rise_alpha_1': 0.5971,
    'decay_beta_0': 0.04,
    'decay_beta_1': 0.01,
    'broad_gauss_sigma_0': 3,
    'broad_gauss_sigma_1': 30,
    'broad_gauss_sigma_2': 0,
    'broad_lorentz_gamma_0': 0.5,
    'broad_lorentz_gamma_1': 1.2,
    'broad_lorentz_gamma_2': 0.75,
}
DIFC = 7476.91
BANK = 144.845
BETA_CELL = (5.1, 6.3, 7.9, 81.0, 97.0, 108.0)
BETA_COMPONENTS = (0.004, 0.005, 0.003, 0.001, -0.0007, 0.0009)
TENSOR_INDICES = ('11', '22', '33', '12', '13', '23')


def observations(mode):
    grid = range(5000, 18001, 10) if mode == 'tof' else (i / 20 for i in range(200, 2201))
    return [(x, 530 + i % 23, 22 + i % 3) for i, x in enumerate(grid)]


def phase_text(name='salt', *, cell_a=CELL, group='F m -3 m', extras=''):
    cell = '\n'.join(
        f'_cell.length_{axis} {value}'
        for axis, value in zip('abc', (cell_a, CELL, CELL), strict=True)
    )
    atoms = '\n'.join(
        f'{label} {element} {x} {x} {x} {"a" if x == 0 else "b"} 1 {uiso} Uiso'
        for label, element, x, uiso in ATOMS
    )
    return f"""data_{name}
_edi.schema_version 3
{cell}
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
_space_group.name_h_m "{group}"
{extras}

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
{atoms}
"""


def beta_source(directory):
    a, b, c, alpha, beta, gamma = BETA_CELL
    structure = phase_text(cell_a=a, group='P 1').replace(' Uiso', ' beta', 1)
    structure = (
        structure
        .replace(f'_cell.length_b {CELL}', f'_cell.length_b {b}')
        .replace(f'_cell.length_c {CELL}', f'_cell.length_c {c}')
        .replace('_cell.angle_alpha 90', f'_cell.angle_alpha {alpha}')
        .replace('_cell.angle_beta 90', f'_cell.angle_beta {beta}')
        .replace('_cell.angle_gamma 90', f'_cell.angle_gamma {gamma}')
        .replace('0.5 b 1', '0.5 a 1')
    )
    tensor = [
        f'{value}()' if i in {0, 3} else str(value) for i, value in enumerate(BETA_COMPONENTS)
    ]
    structure += (
        '\nloop_\n_atom_site_aniso.id\n'
        + ''.join(f'_atom_site_aniso.adp_{index}\n' for index in TENSOR_INDICES)
        + 'Na1 '
        + ' '.join(tensor)
        + '\n'
    )
    return write_project(directory, structure=structure)


def beta_as_u():
    import gemmi  # noqa: PLC0415

    reciprocal = gemmi.UnitCell(*BETA_CELL).reciprocal()
    axis = {'1': reciprocal.a, '2': reciprocal.b, '3': reciprocal.c}
    return [
        value / (2 * math.pi**2 * axis[i] * axis[j])
        for value, (i, j) in zip(BETA_COMPONENTS, TENSOR_INDICES, strict=True)
    ]


def _instrument(mode):
    if mode == 'tof':
        values = {
            'setup_twotheta_bank': BANK,
            'calib_d_to_tof_offset': 0,
            'calib_d_to_tof_linear': DIFC,
            'calib_d_to_tof_quadratic': -1.54,
            'calib_d_to_tof_reciprocal': 0,
        }
        return 'tof_jorgensen_von_dreele', values, TOF_WIDTHS
    values = {
        'setup_wavelength': 2.4 if mode == 'neutron' else 1.54056,
        'calib_twotheta_offset': 0,
    }
    widths = {f'broad_gauss_{k}': CW_WIDTHS[k] for k in 'uvw'}
    widths.update({f'broad_lorentz_{k}': CW_WIDTHS[k] for k in 'xyz'})
    return 'cwl_tch_pseudo_voigt', values, widths


def experiment_text(
    mode, name='bank', *, links='salt 0.4()', overrides=None, sections='', background='1 0 10'
):
    function, instrument, widths = _instrument(mode)
    tof = mode == 'tof'
    source = {
        '_edi.schema_version': 6,
        '_experiment_type.sample_form': 'powder',
        '_experiment_type.beam_mode': '"time-of-flight"' if tof else '"constant wavelength"',
        '_experiment_type.radiation_probe': 'xray' if mode == 'xray' else 'neutron',
        '_experiment_type.scattering_type': 'bragg',
        '_peak_profile.function': function,
        '_peak_profile.cutoff_widths': 20,
        '_background.type': 'chebyshev',
        '_background.x_min': 5000 if tof else 10,
        '_background.x_max': 18000 if tof else 110,
    }
    source.update({f'_instrument.{key}': value for key, value in instrument.items()})
    source.update({f'_instrument_profile.{key}': value for key, value in widths.items()})
    source.update(overrides or {})
    fields = '\n'.join(f'{tag} {value}' for tag, value in source.items() if value is not None)
    data = '\n'.join(f'{x} {y} {sigma}' for x, y, sigma in observations(mode))
    axis = 'time_of_flight' if tof else 'two_theta'
    return f"""data_{name}
{fields}

loop_
_linked_structure.structure_id
_linked_structure.scale
{links}

{sections}
loop_
_background.id
_background.order
_background.coef
{background}

loop_
_data.{axis}
_data.intensity_meas
_data.intensity_meas_su
{data}
"""


def write_project(directory, mode='neutron', *, experiment=None, structure=None):
    (directory / 'structures').mkdir(parents=True)
    (directory / 'experiments').mkdir()
    (directory / 'project.edi').write_text('_edi.schema_version 3\n_metadata.name "Powder salt"\n')
    (directory / 'structures/salt.edi').write_text(structure or phase_text())
    (directory / 'experiments/bank.edi').write_text(experiment or experiment_text(mode))
    return directory


def snapshot(directory):
    return {
        path.relative_to(directory): path.read_bytes()
        for path in directory.rglob('*')
        if path.is_file()
    }


def anisotropic_sample(sample):
    structure = phase_text(group='P 4/m m m')
    structure = structure.replace('_cell.length_c 5.6402', '_cell.length_c 6.3')
    structure = structure.replace('0.5 0.5 0.5 b', '0.5 0.5 0.5 d')
    model = 'uniaxial' if sample == 'size' else 'stephens'
    sections = (
        f'loop_\n_microstructure.structure_id\n_microstructure.{sample}_model\nsalt {model}\n'
    )
    if sample == 'strain':
        sections += (
            'loop_\n_microstructure_strain_coefficient.structure_id\n'
            '_microstructure_strain_coefficient.basis_label\n'
            '_microstructure_strain_coefficient.value\nsalt S004 100\n'
        )
    return structure, sections


def lead_ion_project(directory):
    structure = phase_text().replace('Na1 Na ', 'Pb1 Pb2+ ', 1)
    experiment = experiment_text(
        'xray',
        overrides={
            '_instrument.setup_polarization_coefficient': 0.5,
            '_instrument_profile.broad_lorentz_x': 0,
            '_instrument_profile.broad_lorentz_y': 0,
        },
    )
    return write_project(directory, 'xray', experiment=experiment, structure=structure)
