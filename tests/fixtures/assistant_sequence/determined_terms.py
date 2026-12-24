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
SHARED_WIDTHS = (
    'broad_gauss_u',
    'broad_gauss_v',
    'broad_gauss_w',
    'broad_lorentz_x',
    'broad_lorentz_y',
)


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


def shared_width_files():
    """Two datasets with the same points and one set of widths for both (ADR-0087)."""
    files = dict(project_files('zero'))
    bank = files['experiments/hrpt.edi']
    files['experiments/second.edi'] = bank.replace(b'data_hrpt', b'data_second', 1)
    analysis = files['analysis/analysis.edi'].replace(
        b'_fitting_mode.type single', b'_fitting_mode.type joint'
    )
    if b'_fitting_mode.type' not in analysis:
        analysis += b'\n_fitting_mode.type joint\n'
    names = '\n'.join(f'hrpt.instrument_profile.{width}' for width in SHARED_WIDTHS)
    shared = f'\nloop_\n_parametric_fit_shared.parameter_unique_name\n{names}\n'
    files['analysis/analysis.edi'] = analysis + shared.encode()
    return files


def refused_relation_files():
    """Two copies of the LaB6 pattern share S/L, and the second cannot tie its D/L to it.

    The name the sequence gives that relation's alias already names another parameter.
    """
    files = source_files('pd-neut-cwl_lab6-echidna_fcj-asymmetry')
    bank = files.pop('experiments/echidna.edi').decode()
    bank = re.sub(r'(?m)^(_instrument_profile\.asym_fcj_[sd]l) \S+$', r'\1 0', bank)
    # The widths, the zero and the cell stay as published: only the asymmetry and the scales vary.
    bank = re.sub(r'(?m)^(_instrument_profile\.asym_fcj_[sd]l 0)$', r'\1()', bank)
    for name in ('a', 'b'):
        renamed = bank.replace('data_echidna', f'data_{name}', 1)
        files[f'experiments/{name}.edi'] = renamed.encode()
    files['analysis/analysis.edi'] = (
        b'_edi.schema_version 3\n_fitting_mode.type joint\n'
        b'\nloop_\n_joint_fit.experiment_id\n_joint_fit.weight\na 0.5\nb 0.5\n'
        b'\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
        b'fcj_sl_b b.instrument_profile.broad_gauss_u\n'
        b'\nloop_\n_parametric_fit_shared.parameter_unique_name\n'
        b'a.instrument_profile.asym_fcj_sl\n'
    )
    return files


@cache
def project_files(variant):
    if variant == 'shared-widths':
        return shared_width_files()
    if variant == 'refused-relation':
        return refused_relation_files()
    if variant in {'background-pair', 'background-optimal'}:
        return background_files(already_optimal=variant == 'background-optimal')
    if variant == 'background-correlated':
        return background_files(already_optimal=False, intercept=100)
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


def determined_pattern(folder, variant):
    project = folder / variant
    write_files(project, project_files(variant))
    return project
