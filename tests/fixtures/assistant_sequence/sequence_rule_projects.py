"""Small powder fitting fixtures with observations from the pinned crysta SDK."""

import subprocess
import tempfile
from bisect import bisect_left
from functools import cache
from pathlib import Path

import gemmi

from tests.conftest import crysta_reference_prefix
from tests.fixtures.assistant_sequence.oracles import CASES
from tests.fixtures.example_text import replaced
from tests.fixtures.rank_deficiency import catalogue

FCJ = 'pd-neut-cwl_lab6-echidna_fcj-asymmetry'
CEB6 = 'pd-neut-cwl_ceb6-d20'
COMMON_APERTURE = 0.062
DISTINCT_SOURCE = 0.052
DISTINCT_DETECTOR = 0.073
CELL_SCALE_DIVISOR = (4 * 4 * 2) ** 2

CERIA_STANDARD = 'ceria-standard'
_VARIANTS = {
    'fcj-common': (FCJ, 'echidna', COMMON_APERTURE, COMMON_APERTURE, 0.0),
    'fcj-weak': (FCJ, 'echidna', COMMON_APERTURE, COMMON_APERTURE, 0.0),
    'fcj-distinct': (FCJ, 'echidna', DISTINCT_SOURCE, DISTINCT_DETECTOR, DISTINCT_DETECTOR),
    'ceb6-full': (CEB6, 'd20', None, None, None),
}
_COMMON = {'fcj-common', 'fcj-weak'}


def write_files(folder, files):
    for name, content in files.items():
        path = folder / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(content)


def plain_fit(project, folder):
    """Fit, then take back the result tables the fit writes into the project's folder.

    The folder is the registered input again, and the project keeps the fitted values.
    """
    before = {path: path.read_bytes() for path in folder.rglob('*') if path.is_file()}
    fitted = project.analysis.fit()
    for path in [path for path in folder.rglob('*') if path.is_file()]:
        if path in before:
            path.write_bytes(before[path])
        else:
            path.unlink()
    return fitted


def marked_apertures(header, source, detector):
    for name, value in (('asym_fcj_sl', source), ('asym_fcj_dl', detector)):
        old = f'_instrument_profile.{name} 0.08\n'
        header = replaced(header, old, f'_instrument_profile.{name} {value}\n')
    return header


def scale_headers(header):
    full = replaced(header, 'ceb6 1 false .', 'ceb6 6 true .')
    magnetic = 'ceb6_55_360 0.0317392578125'
    truth = replaced(full, magnetic, f'ceb6_55_360 {6 / CELL_SCALE_DIVISOR}')
    start = replaced(full, 'ceb6 6 true .', 'ceb6 3() true .')
    start = replaced(start, magnetic, 'ceb6_55_360 0.013()')
    return truth, start


def aperture_headers(header, source, detector, detector_start):
    header = replaced(header, 'lab6 42.98374()', 'lab6 42.98374')
    return (
        marked_apertures(header, source, detector),
        marked_apertures(header, '0.04()', f'{detector_start}()'),
    )


def calculate(files, experiment):
    with tempfile.TemporaryDirectory() as temporary:
        root = Path(temporary)
        write_files(root, files)
        solver = crysta_reference_prefix() / 'bin/crysta'
        subprocess.run(
            [str(solver), str(root), 'calc'], check=True, capture_output=True, timeout=15
        )
        calculated = gemmi.cif.read_file(str(root / experiment)).sole_block()
        intensities = calculated.get_mmcif_category('_data_calc.')
    return {
        float(x): value
        for x, value in zip(intensities['x'], intensities['intensity_calc'], strict=True)
        if isinstance(value, str)
    }


def excluded_regions(content):
    columns = (
        gemmi.cif
        .read_string(content.decode())
        .sole_block()
        .get_mmcif_category('_excluded_region.')
    )
    return tuple(
        (float(lo), float(hi))
        for lo, hi in zip(columns.get('start', ()), columns.get('end', ()), strict=True)
    )


def measured_rows(rows, calculated, masks):
    points = sorted(calculated)
    measurements = []
    for x, identity, observed, su in rows:
        center = float(x)
        if any(lo <= center <= hi for lo, hi in masks):
            measurements.append([x, identity, observed, su])
            continue
        index = bisect_left(points, center - 0.0001)
        if index == len(points) or points[index] > center + 0.0001:
            message = f'The standalone solver did not calculate the unmasked coordinate {x}'
            raise ValueError(message)
        measurements.append([x, identity, calculated[points[index]], su])
    return measurements


def source_files(case):
    project = CASES / case / 'project'
    return {
        path.relative_to(project).as_posix(): path.read_bytes() for path in project.rglob('*.edi')
    }


def background_covering(header, window):
    prefix, coefficients = header.split('_background.intensity\n', 1)
    records, rest = coefficients.split('\n\n', 1)
    rows = records.splitlines()
    positions = [float(row.split()[1]) for row in rows]
    begin = max(0, bisect_left(positions, window[0]) - 1)
    end = bisect_left(positions, window[1]) + 1
    retained = '\n'.join(rows[begin:end])
    return f'{prefix}_background.intensity\n{retained}\n\n{rest}'


def with_tenfold_error(row):
    """Keep what the rounding adds to the sum of squares below the least gain that counts."""
    *point, error = row
    return [*point, f'{10 * float(error):g}']


def magnetic_tie_project_files():
    files = source_files(CEB6)
    experiment = 'experiments/d20.edi'
    # Keep the tie-only note and refusal cases within the two-percent limit for a fixed moment.
    entered = 0.99 * 3 / CELL_SCALE_DIVISOR
    text = replaced(files[experiment], b'ceb6 1 false .', b'ceb6 3(4) true .')
    files[experiment] = replaced(
        text, b'ceb6_55_360 0.0317392578125', f'ceb6_55_360 {entered:.12g}'.encode()
    )
    files['analysis/analysis.edi'] += b"""
_fit_result.result_kind deterministic
_fit_result.success true
_fit_result.iterations 9
_fit_result.reduced_chi_square 2.83
_fit_result.exit_reason done
_fit_result.scope single

loop_
_fit_result_parameter.id
_fit_result_parameter.value
_fit_result_parameter.uncertainty
d20.linked_structure.ceb6.scale 3 4
"""
    return files


@cache
def project_files(name):
    if name == CERIA_STANDARD:
        return catalogue.project_files(catalogue.CERIA)
    if name == 'ceb6-tie-only':
        return magnetic_tie_project_files()
    if name not in _VARIANTS:
        return {}
    case, bank, *apertures = _VARIANTS[name]
    files = source_files(case)
    experiment = f'experiments/{bank}.edi'
    header, data = files[experiment].decode().split('_data.intensity_meas_su\n', 1)
    data, tag, metadata = data.partition('\n_experiment_type.sample_form')
    # The common FCJ aperture is identifiable from the isolated low-angle
    # LaB6 (100) reflection. The separate-aperture and magnetic cases keep
    # their broader measurement ranges.
    window = (20, 26) if name in _COMMON else (16, 55)
    if name in _COMMON:
        # Bracketing knots preserve the same piecewise-linear background over
        # the retained observations without loading the rest of the table.
        header = background_covering(header, window)
    angles = (
        line.split()
        for line in data.splitlines()
        if line.strip() and window[0] <= float(line.split()[0]) <= window[1]
    )
    rows = [
        [x, str(index), observed, su] for index, (x, _, observed, su) in enumerate(angles, start=1)
    ]
    if name == 'fcj-weak':
        rows = [with_tenfold_error(row) for row in rows]
    truth, start = scale_headers(header) if case == CEB6 else aperture_headers(header, *apertures)

    def encode(initial, observations):
        text = '\n'.join(' '.join(row) for row in observations)
        return f'{initial}_data.intensity_meas_su\n{text}{tag}{metadata}\n'.encode()

    masks = excluded_regions(files[experiment])
    files[experiment] = encode(truth, rows)
    files[experiment] = encode(start, measured_rows(rows, calculate(files, experiment), masks))
    return files


def stage_rule_project(tmp_path, name):
    folder = tmp_path / name
    write_files(folder, project_files(name))
    return folder
