"""Independent input documents for the zero-width limit of sample models."""

from itertools import product

from tests.fixtures.shape_freedom.generate import cif_loop, structure_document

# All Laue classes including the two hexagonal -3m settings (International Tables A, 3.1.2.1).
SETTINGS = (
    'triclinic',
    'monoclinic-b',
    'orthorhombic',
    'tetragonal-4m',
    'tetragonal-4mmm',
    'trigonal-3',
    'trigonal-3m1',
    'trigonal-31m',
    'hexagonal-6m',
    'hexagonal-6mmm',
    'cubic-m3',
    'cubic-m3m',
)
NO_MODEL = ('none', 'None')
SIZE_OPTIONS = (
    NO_MODEL,
    ('isotropic', 'Isotropic'),
    ('uniaxial', 'Uniaxial'),
    ('ellipsoid', 'Ellipsoid'),
    ('shape', 'Crystallite shape'),
    ('harmonic', 'Spherical harmonics'),
)
STRAIN_OPTIONS = (
    NO_MODEL,
    ('isotropic', 'Isotropic'),
    ('stephens', 'Stephens'),
)
MODELS = {
    'size': tuple(token for token, _label in SIZE_OPTIONS),
    'strain': tuple(token for token, _label in STRAIN_OPTIONS),
}
CATALOGUES = [f'{mode}--orthorhombic--2--size--catalogue' for mode in ('cw', 'tof')]
CASES = [
    f'{mode}--{setting}--{phases}--{family}--{model}'
    for (mode, setting, phases), (family, models) in product(
        product(('cw', 'tof'), SETTINGS, (1, 2)), MODELS.items()
    )
    for model in models
]
INVALID = [
    f'{mode}--cubic-m3m--{phases}--size--outside'
    for mode, phases in product(('cw', 'tof'), (1, 2))
]
SEEDED = [
    f'{mode}--cubic-m3m--{phases}--size--carry-{model}'
    for mode, phases, model in product(('cw', 'tof'), (1, 2), ('shape', 'ellipsoid'))
]

COMMON = """data_pattern
_edi.schema_version 6
_experiment_type.sample_form powder
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_experiment_type.dimensionality 1d
_calculator.type crysta
_absorption.type none
_peak_profile.cutoff_widths 20
"""

BEAMS = {
    'cw': """_experiment_type.beam_mode 'constant wavelength'
_instrument.setup_wavelength 1.54056
_instrument.calib_twotheta_offset 0.033
_peak_profile.function cwl_tch_pseudo_voigt
_instrument_profile.broad_gauss_u 0.03
_instrument_profile.broad_gauss_v 0
_instrument_profile.broad_gauss_w 0.09
_instrument_profile.broad_lorentz_x 0.016
_instrument_profile.broad_lorentz_y 0.012
""",
    'tof': """_experiment_type.beam_mode time-of-flight
_instrument.calib_d_to_tof_linear 7000
_instrument.calib_d_to_tof_quadratic 0
_instrument.calib_d_to_tof_offset 17
_instrument.setup_twotheta_bank 90
_peak_profile.function tof_jorgensen_von_dreele
_instrument_profile.rise_alpha_0 0.11
_instrument_profile.rise_alpha_1 0
_instrument_profile.decay_beta_0 0.067
_instrument_profile.decay_beta_1 0
_instrument_profile.broad_gauss_sigma_0 1600
_instrument_profile.broad_gauss_sigma_1 0
_instrument_profile.broad_gauss_sigma_2 0
_instrument_profile.broad_lorentz_gamma_0 11
_instrument_profile.broad_lorentz_gamma_1 0
_instrument_profile.broad_lorentz_gamma_2 0
""",
}


def choices(case_id):
    mode, setting, phases, family, model = case_id.split('--')
    return (
        mode,
        setting,
        int(phases),
        family,
        'shape' if model == 'outside' else model.removeprefix('carry-'),
    )


def cubic_uniaxial(case_id):
    _, setting, _, _, model = choices(case_id)
    # Cubic rotations permute coordinate axes with no common invariant line.
    return setting.startswith('cubic') and model == 'uniaxial'


def _rows(mode, phases, family, model, stage):
    seeded = stage == 'seeded'
    current = 'isotropic' if seeded or (model == 'none' and stage == 'working') else 'none'
    if stage == 'selected':
        current = model
    if stage in {'domain', 'valid-shape'}:
        current = 'shape'
    rows = []
    if current != 'none':
        row = {'structure_id': 'phase', 'size_model': 'none', 'strain_model': 'none'}
        row[f'{family}_model'] = current
        if current == 'isotropic' and seeded:
            row['size_lorentz'] = '0.14' if mode == 'cw' else '3.2'
        rows.append(row)
    if phases == 2:
        rows.append({
            'structure_id': 'spectator',
            'size_model': 'isotropic',
            'strain_model': 'none',
            'size_lorentz': '0.037' if mode == 'cw' else '0.61',
        })
    text = cif_loop('microstructure', rows)
    if current == 'shape':
        shape = {'structure_id': 'phase', 'shape': 'ellipsoid'}
        if stage in {'domain', 'valid-shape'}:
            shape.update(length_1='29', size_tau='2' if stage == 'domain' else '1.2')
        text += cif_loop('microstructure_shape', [shape])
    return text


def project_files(case_id, stage=None):
    mode, setting, phases, family, model = choices(case_id)
    if stage is None:
        stage = 'domain' if case_id in INVALID else 'working'
    documents = {
        'project.edi': b'_edi.schema_version 3\n_metadata.name width_limit\n',
        'analysis/analysis.edi': (
            b'_edi.schema_version 3\n_fitting_mode.type single\n_minimizer.max_iterations 1\n'
        ),
        'structures/phase.edi': structure_document(setting).encode('ascii'),
    }
    links = [{'structure_id': 'phase', 'scale': '0.005()'}]
    if phases == 2:
        documents['structures/spectator.edi'] = structure_document(
            setting, 'spectator', dilation=1.13
        ).encode('ascii')
        links.append({'structure_id': 'spectator', 'scale': '0.003'})
    axis, grid = (
        ('two_theta', (20 + n / 2 for n in range(181)))
        if mode == 'cw'
        else ('time_of_flight', range(7800, 34001, 80))
    )
    experiment = COMMON + BEAMS[mode] + cif_loop('linked_structure', links)
    experiment += _rows(mode, phases, family, model, stage)
    experiment += f'loop_\n_data.{axis}\n_data.intensity_meas\n_data.intensity_meas_su\n'
    experiment += ''.join(f'{x:g} {100 + n % 17} 1\n' for n, x in enumerate(grid))
    documents['experiments/pattern.edi'] = experiment.encode('ascii')
    return documents


def materialize(root, case_id, stage=None):
    for relative, content in project_files(case_id, stage).items():
        target = root / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(content)
    return root
