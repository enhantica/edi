"""Analytic neutron powder observations and their disposable project files."""

from pathlib import Path
from tempfile import TemporaryDirectory

import numpy as np

from tests.fixtures.constraint_expressions.project import materialize
from tests.fixtures.phase_factors.reference import axial_profiles

POINT_COUNT = 3001
COLUMNS = 'loop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'


def powder_model(tmp_path, *, scale='0.8()', background='1()', profile=None):
    materialize(tmp_path, polynomial=True, observations=[])
    structure = tmp_path / 'structures/phase.edi'
    structure.write_text(
        structure
        .read_text()
        .replace('_cell.length_b 4.1', '_cell.length_b 3.95')
        .replace('_cell.length_c 4.1', '_cell.length_c 2')
        .replace('0.7 0.3', '0.7 0')
        .replace('0.3 0.8', '0.3 0'),
        encoding='ascii',
    )
    bank = tmp_path / 'experiments/bank.edi'
    text = bank.read_text().split(COLUMNS)[0].replace('phase 0\n', f'phase {scale}\n')
    text = text.replace('base 0 4()\nramp 1 1()\ncurve 2 3\n', f'base 0 {background}\n')
    profile = profile or ('0', '0', '0.0025', '0')
    for term, initial, value in zip(
        ('gauss_u', 'gauss_v', 'gauss_w', 'lorentz_x'),
        ('0', '0', '0.15', '0'),
        profile,
        strict=True,
    ):
        text = text.replace(f'_peak.broad_{term} {initial}\n', f'_peak.broad_{term} {value}\n')
    return bank, text


def rows_text(rows):
    return ''.join(f'{x:.17g} {y:.17g} {su:.17g}\n' for x, y, su in rows)


def signed_pattern():
    grid = np.linspace(20, 24.5, POINT_COUNT)
    profile = np.sum(axial_profiles(grid)[0], axis=0) / 0.8
    sigma = 0.75 + np.arange(POINT_COUNT) % 4 * 0.2
    design = np.column_stack((profile, np.ones_like(profile)))
    rng = np.random.default_rng(481)
    noise = rng.normal(0, sigma)
    zeros = np.flatnonzero(profile == 0)[::17]
    noise[zeros] = 0
    nonzero = np.ones(POINT_COUNT, dtype=bool)
    nonzero[zeros] = False
    active = design[nonzero] / sigma[nonzero, None]
    projection = np.linalg.lstsq(active, noise[nonzero] / sigma[nonzero], rcond=None)[0]
    noise[nonzero] -= design[nonzero] @ projection
    counts = design @ [0.5, 0] + noise
    weighted = design / sigma[:, None]
    covariance = np.linalg.inv(weighted.T @ weighted)
    covariance *= np.dot(noise / sigma, noise / sigma) / (POINT_COUNT - 2)
    return np.column_stack((grid, counts, sigma)), np.sqrt(np.diag(covariance))


def stage_route(tmp_path, route, rows):
    bank, header = powder_model(tmp_path)
    seed = rows if route == 'project' else [(20, 1, 1), (24.5, 1, 1)]
    bank.write_text(header + COLUMNS + rows_text(seed), encoding='ascii')
    if route == 'scan':
        scan = tmp_path / 'experiments/scan'
        scan.mkdir()
        (scan / '1.xye').write_text(rows_text(rows), encoding='ascii')
        analysis = tmp_path / 'analysis/analysis.edi'
        analysis.write_text(
            analysis.read_text().replace(
                '_fitting_mode.type single', '_fitting_mode.type sequential'
            )
            + '_sequential_fit.data_dir experiments/scan\n_sequential_fit.file_pattern *.xye\n'
            + '_sequential_fit.template_file 1.xye\n',
            encoding='ascii',
        )
    if route == 'xye':
        (tmp_path / 'pattern.xye').write_text(rows_text(rows), encoding='ascii')
    elif route == 'cif':
        (tmp_path / 'pattern.cif').write_text(header + COLUMNS + rows_text(rows), encoding='ascii')


def stage_width_limit(tmp_path):
    bank, limited = powder_model(
        tmp_path, scale='0.5', background='0', profile=('0.1', '-0.04', '0.005()', '0.5')
    )
    grid = np.linspace(20, 24.5, 1201)
    signal = np.sum(axial_profiles(grid)[0], axis=0) / 0.8
    pattern = rows_text(np.column_stack((grid, 0.5 * signal + 0.2, np.ones_like(grid))))
    # The observed Gaussian has a 0.05 degree FWHM. The limited bank's fixed Lorentzian
    # is broader even at zero Gaussian variance. The other bank has an exact model match.
    bank.write_text(
        limited + COLUMNS + pattern,
        encoding='ascii',
    )
    other = limited.replace('data_bank', 'data_other', 1)
    other = other.replace('_peak.broad_lorentz_x 0.5', '_peak.broad_lorentz_x 0')
    other = other.replace('_peak.broad_gauss_w 0.005()', '_peak.broad_gauss_w 0.008()')
    other = other.replace('_peak.broad_gauss_u 0.1', '_peak.broad_gauss_u 0')
    other = other.replace('_peak.broad_gauss_v -0.04', '_peak.broad_gauss_v 0')
    other = other.replace('phase 0.5\n', 'phase 0.3()\n').replace('base 0 0\n', 'base 0 3()\n')
    (tmp_path / 'experiments/other.edi').write_text(
        other + COLUMNS + pattern,
        encoding='ascii',
    )
    analysis = tmp_path / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('_fitting_mode.type single', '_fitting_mode.type joint')
        + 'loop_\n_joint_fit.experiment_id\n_joint_fit.weight\nbank 1\nother 1\n',
        encoding='ascii',
    )


def selected_rows(*, invalid=False):
    rows, _ = signed_pattern()
    if not invalid:
        return rows
    rows[:, 1] += 12
    return np.vstack((rows, [24.51, 100000, 0]))


POWDER_WEIGHT_ROWS = (
    (30, 19, 0.103, 2.5),
    (30.25, 23, 0.25, 2),
    (30.5, 16, 1, 1),
    (30.75, 24, 0.25, 2),
    (31, 15, 1, 1),
    (31.25, 26, 0.25, 2),
    (31.5, 20, 1, 1),
    (31.75, 22, 0.25, 2),
)
ZERO_WEIGHT_OUTLIER = (32, 900, 0, 1)


def write_weight_cif(path, rows=POWDER_WEIGHT_ROWS, *, explicit_su=False):
    """Make a processed powder CIF without using standard reference material data."""
    text = (
        'data_weighted\n'
        '_easydiffraction_experiment_type.sample_form powder\n'
        "_easydiffraction_experiment_type.beam_mode 'constant wavelength'\n"
        '_easydiffraction_experiment_type.radiation_probe neutron\n'
        '_easydiffraction_experiment_type.scattering_type bragg\n'
        '_pd_proc_wavelength 1.54\n'
        'loop_\n_pd_meas_2theta_scan\n_pd_proc_intensity_total\n_pd_proc_ls_weight\n'
    )
    if explicit_su:
        text += '_pd_proc_intensity_total_su\n'
    for angle, intensity, weight, su in rows:
        text += f'{angle} {intensity} {weight}' + (f' {su}' if explicit_su else '') + '\n'
    path.write_text(text, encoding='ascii')
    return path


def project_files(name):
    """The fit-site policy verifies all bytes before admitting a fit."""
    with TemporaryDirectory() as directory:
        root = Path(directory)
        if name == 'width-limit':
            stage_width_limit(root)
        elif name == 'cif-weight':
            bank, header = powder_model(root, scale='0', background='1()')
            bank.write_text(
                header + COLUMNS + rows_text([(20, 1, 1), (24.5, 1, 1)]), encoding='ascii'
            )
        elif name.startswith(('signed-', 'invalid-')):
            kind, route = name.split('-', 1)
            stage_route(root, route, selected_rows(invalid=kind == 'invalid'))
        else:
            return {}
        return {
            path.relative_to(root).as_posix(): path.read_bytes()
            for path in root.rglob('*')
            if path.is_file()
        }


def write_project(folder, name):
    root = folder / name
    for relative, data in project_files(name).items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(data)
    return root
