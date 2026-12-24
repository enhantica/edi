"""Patterns with authored profile and moment values, calculated by standalone crysta."""

import math
import re
from functools import cache

from tests.fixtures.assistant_sequence.oracles import ROOT
from tests.fixtures.assistant_sequence.sequence_rule_projects import (
    calculate,
    excluded_regions,
    measured_rows,
    source_files,
    write_files,
)

X = 'experiment.instrument_profile.broad_lorentz_x'
Y = 'experiment.instrument_profile.broad_lorentz_y'
SCALE = 'experiment.linked_structures[lbco].scale'
MOMENT_Y = 'structure.atom_site_moment[Co1].crystalaxis_y'
MOMENT_Z = 'structure.atom_site_moment[Co1].crystalaxis_z'
BACKGROUND_A = 'experiment.background[1].coef'
BACKGROUND_B = 'experiment.background[2].coef'
LORENTZ_Y = 0.18
MOMENT_Y_TRUTH = 2.4
MOMENT_Z_START = 2.0
WEAK_SCALE_START = 0.3
KEPT_CONSTANT_START = 100
TRAPPED_WIDTH = 0.6
# A time-of-flight rate is its base plus the first-order term over d (rise) or d^4 (decay).
# Each variant: the freed term, its known value, the project's start, the rates that differ.
FIRST_ORDER_RATES = {
    'rise-negative-base': ('rise_alpha_1', 0.1, 0.13, {'rise_alpha_0': -0.02}),
    'decay-negative-base': ('decay_beta_1', 0.2, 0.25, {'decay_beta_0': -0.005}),
    # So slow a rise that the peaks ask for more reflections than the engine lists.
    'rise-vanishing-base': ('rise_alpha_1', 0.1, 0.13, {'rise_alpha_0': 1e-9}),
    # The pattern does not change with a rise this fast, so a fit from there cannot move it.
    'rise-positive-base': ('rise_alpha_1', 0.1, 1000, {'rise_alpha_0': 0.02}),
}


def powder_input(content):
    header, data = content.decode().split('_data.intensity_meas_su\n', 1)
    data, tag, tail = data.partition('\n_experiment_type.sample_form')
    header = header.replace('()', '').replace(
        '_background_estimate.mode auto', '_background_estimate.mode manual'
    )
    rows = [
        [x, str(i), observed, su]
        for i, (x, observed, su) in enumerate(
            (line.split() for line in data.splitlines() if line.strip()), start=1
        )
        if 38 <= float(x) <= 95 and i % 2 == 0
    ]
    return header, rows, tag + tail


def width_headers(header, variant):
    true_x = -0.08 if variant == 'negative' else 0
    truth = (
        header
        .replace('_instrument_profile.broad_gauss_w 0.1', '_instrument_profile.broad_gauss_w 0.25')
        .replace(
            '_instrument_profile.broad_lorentz_y 0.08',
            f'_instrument_profile.broad_lorentz_y {LORENTZ_Y}',
        )
        .replace(
            '_instrument_profile.broad_lorentz_x 0',
            f'_instrument_profile.broad_lorentz_x {true_x}',
        )
    )
    if variant == 'weak-scale':
        truth = truth.replace('lbco 9\n', 'lbco 0.02\n')
        return truth, truth.replace('lbco 0.02\n', f'lbco {WEAK_SCALE_START}\n')
    start = truth.replace(
        f'_instrument_profile.broad_lorentz_x {true_x}', '_instrument_profile.broad_lorentz_x 0.04'
    ).replace('lbco 9\n', 'lbco 8\n')
    if variant == 'release':
        start = start.replace(
            f'_instrument_profile.broad_lorentz_y {LORENTZ_Y}',
            '_instrument_profile.broad_lorentz_y 0.12',
        )
    return truth, start


def encode_pattern(header, observations, tail):
    text = '\n'.join(f'{x} {observed} {sigma}' for x, _, observed, sigma in observations)
    return f'{header}_data.intensity_meas_su\n{text}\n{tail}'.encode()


def with_errors(rows):
    """Give each calculated intensity an error of one sigma, with alternating sign."""
    for i, row in enumerate(rows):
        sigma = max(1.0, math.sqrt(abs(float(row[2]))))
        row[2:] = [f'{float(row[2]) + sigma * (-1) ** i:.10g}', f'{sigma:.10g}']
    return rows


def add_observations(files, experiment, truth, rows, tail, variant):
    if variant == 'zero':
        # The observations are centred on X = 0. The small prescribed component
        # of the measurement error makes the unconstrained optimum positive and weak.
        truth = truth.replace(
            '_instrument_profile.broad_lorentz_x 0\n',
            '_instrument_profile.broad_lorentz_x 0.00005\n',
        )
    files[experiment] = encode_pattern(truth, rows, tail)
    masks = excluded_regions(files[experiment])
    measurements = measured_rows(rows, calculate(files, experiment), masks)
    for i, row in enumerate(measurements):
        intensity = float(row[2])
        sigma = 50 if variant == 'weak-scale' else max(1.0, 0.02 * math.sqrt(abs(intensity)))
        row[2:] = [f'{intensity + sigma * (-1) ** i:.10g}', f'{sigma:.10g}']
    return measurements


@cache
def project_files(variant):
    if variant in {'background-pair', 'background-optimal'}:
        return background_files(already_optimal=variant == 'background-optimal')
    if variant == 'background-correlated':
        return background_files(already_optimal=False, intercept=100)
    if variant in {'kept-constant', 'trapped-width'}:
        return trapped_width_files() if variant == 'trapped-width' else kept_constant_files()[0]
    if variant in FIRST_ORDER_RATES:
        return first_order_rate_files(*FIRST_ORDER_RATES[variant])
    if variant not in {'zero', 'negative', 'release', 'moment', 'weak-scale'}:
        return {}
    magnetic = variant == 'moment'
    case, bank = (
        ('pd-neut-cwl_cosio-d20_2k', 'd20') if magnetic else ('pd-neut-cwl_lbco-hrpt', 'hrpt')
    )
    files = {path: raw.replace(b'()', b'') for path, raw in source_files(case).items()}
    experiment = f'experiments/{bank}.edi'
    header, rows, tail = powder_input(files[experiment])
    phase = 'structures/cosio.edi'
    planted = f'Co1 1 {MOMENT_Y_TRUTH} 0 Mx,My,Mz'.encode()
    if magnetic:
        files[phase] = files[phase].replace(b'()', b'').replace(b'Co1 2 2 2 Mx,My,Mz', planted)
        truth, start = header, header
    else:
        truth, start = width_headers(header, variant)

    measurements = add_observations(files, experiment, truth, rows, tail, variant)
    files[experiment] = encode_pattern(start, measurements, tail)
    if magnetic:
        seeded = f'Co1 1 1.2 {MOMENT_Z_START} Mx,My,Mz'.encode()
        files[phase] = files[phase].replace(planted, seeded)
    return files


def background_files(*, already_optimal, intercept=0.04):
    source = ROOT / 'tests/fixtures/fit_quality/uncertainty'
    files = {
        file.relative_to(source).as_posix(): file.read_bytes() for file in source.rglob('*.edi')
    }
    analysis = 'analysis/analysis.edi'
    files[analysis] = files[analysis].partition(b'\nloop_\n_alias.id')[0] + b'\n'
    experiment = 'experiments/bank.edi'
    header = files[experiment].decode().split('_data.intensity_meas_su\n', 1)[0]
    start = 80 if already_optimal else 20
    header = (
        header
        .replace('1 0 4()', f'1 0 {start}')
        .replace('2 1 1()', '2 1 0')
        .replace('3 2 3', '3 2 0')
        .replace(
            '_background.type polynomial',
            '_background.type polynomial\n_background_estimate.mode manual',
        )
    )
    residuals = (1, -1, 1, -1, 0, -1, 1, -1, 1)
    rows = []
    for i, noise in zip(range(-4, 5), residuals, strict=True):
        x = 80 + i * 0.4
        # The two basis columns are 1 and (x / 40 - 1). The symmetric residual
        # is orthogonal to both. On this grid their covariance correlation
        # is below -0.999. The 100-unit intercept makes both terms determined
        # while leaving the correlation unchanged.
        intensity = 80 if already_optimal else 80 * (x / 40 - 1) + intercept
        rows.append(f'{x:g} {intensity + noise:g} 1')
    files[experiment] = (header + '_data.intensity_meas_su\n' + '\n'.join(rows) + '\n').encode()
    return files


@cache
def kept_constant_files():
    """Lorentzian peaks on no background, and the best constant when their tails are left out.

    The width starts at zero, so a constant fitted first takes over the tails and is determined.
    With the width free the constant is zero within its uncertainty.
    """
    files = {
        path: raw.replace(b'()', b'')
        for path, raw in source_files('pd-neut-cwl_lbco-hrpt').items()
    }
    experiment = 'experiments/hrpt.edi'
    header, rows, tail = powder_input(files[experiment])
    before, rest = header.split('_background.type', 1)
    after = rest[rest.index('loop_\n_data.') :]

    def header_with(constant, lorentz_y):
        return (
            f'{before}_background.type chebyshev\n'
            '_background.x_min 38\n_background.x_max 95\n\n'
            'loop_\n_background.id\n_background.order\n_background.coef\n'
            f'1 0 {constant}\n\n{after}'
        ).replace(
            '_instrument_profile.broad_lorentz_y 0.08',
            f'_instrument_profile.broad_lorentz_y {lorentz_y}',
        )

    files[experiment] = encode_pattern(header_with(0, LORENTZ_Y), rows, tail)
    masks = excluded_regions(files[experiment])
    measured = with_errors(measured_rows(rows, calculate(files, experiment), masks))
    files[experiment] = encode_pattern(header_with(0, 0), measured, tail)
    without_tails = measured_rows(measured, calculate(files, experiment), masks)
    weights = [float(row[3]) ** -2 for row in measured]
    # Linear least squares of one constant: the weighted mean of what the peaks leave.
    left = (
        weight * (float(row[2]) - float(peaks[2]))
        for weight, row, peaks in zip(weights, measured, without_tails, strict=True)
    )
    constant = sum(left) / sum(weights)
    files[experiment] = encode_pattern(header_with(KEPT_CONSTANT_START, 0), measured, tail)
    return files, constant


def trapped_width_files():
    """Peaks broadened by the Lorentzian width alone, so that a fit from zero width fails.

    Without that width the peaks are far narrower than the step. The few points they still touch
    drive the scale to zero, and the width then has no effect. The project starts near the
    known width.
    """
    files = {
        path: raw.replace(b'()', b'')
        for path, raw in source_files('pd-neut-cwl_lbco-hrpt').items()
    }
    experiment = 'experiments/hrpt.edi'
    header, rows, tail = powder_input(files[experiment])
    for name, value in {'gauss_u': 0, 'gauss_v': 0, 'gauss_w': 7e-05}.items():
        header = re.sub(rf'(_instrument_profile\.broad_{name}) \S+', rf'\1 {value}', header)

    def header_with(width):
        return header.replace(
            '_instrument_profile.broad_lorentz_y 0.08',
            f'_instrument_profile.broad_lorentz_y {width}',
        )

    files[experiment] = encode_pattern(header_with(TRAPPED_WIDTH), rows, tail)
    masks = excluded_regions(files[experiment])
    measured = with_errors(measured_rows(rows, calculate(files, experiment), masks))
    files[experiment] = encode_pattern(header_with(1.1 * TRAPPED_WIDTH), measured, tail)
    return files


def first_order_rate_files(term, known, start, others):
    files = {
        path: raw.replace(b'()', b'') for path, raw in source_files('pd-neut-tof_si-sepd').items()
    }
    experiment = 'experiments/sepd.edi'
    header, data = files[experiment].decode().split('_data.intensity_meas_su\n', 1)
    header = header.replace('tof_jorgensen_von_dreele', 'tof_jorgensen')
    points = [line.split() for line in data.splitlines() if line.strip()]
    rows = [
        [x, str(i), observed, su]
        for i, (x, observed, su) in enumerate(points)
        if 8000 <= float(x) <= 16000 and i % 2 == 0
    ]
    usual = {'rise_alpha_1': 0.1, 'decay_beta_0': 0.04, 'decay_beta_1': 0}

    def header_with(value):
        text = header
        for name, rate in (usual | others | {term: value}).items():
            text = re.sub(rf'(_instrument_profile\.{name}) \S+', rf'\1 {rate}', text)
        return text

    files[experiment] = encode_pattern(header_with(known), rows, '')
    measured = with_errors(measured_rows(rows, calculate(files, experiment), ()))
    files[experiment] = encode_pattern(header_with(start), measured, '')
    return files


def determined_pattern(folder, variant):
    project = folder / variant
    write_files(project, project_files(variant))
    return project
