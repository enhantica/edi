"""Authored observations for series and selected-point result projections."""

import csv
import os
from functools import partial
from math import radians, sin
from pathlib import Path
from tempfile import TemporaryDirectory

import edi

from tests.fixtures.c13_t6_background.project import materialize as background_project
from tests.fixtures.joint_series import cases as joint
from tests.fixtures.rank_deficiency.lifecycles import materialize as linear

ROW_PATH = 'structure.cell.length_b'


def series(root, *, two_banks=False, full_rank=False):
    linear(root, 'near')
    analysis = root / 'analysis/analysis.edi'
    public = analysis.read_text().replace('_fitting_mode.type single', '_fitting_mode.type joint')
    public += '\n_sequential_fit.data_dir scan\n'
    scan = root / 'scan'
    scan.mkdir()
    bank = root / 'experiments/experiment.edi'
    delimiter = '_data.intensity_meas_su\n'
    near_rows = bank.read_text().split(delimiter, 1)[1]
    # The later design has u=t/8 and independent unit errors. Its residual
    # (1,-2,1,0,0,0,1,-2,1) is orthogonal to the two polynomial columns.
    residual = [1, -2, 1, 0, 0, 0, 1, -2, 1]
    full_rows = ''.join(
        f'{40 + 5 * t} {5 + t / 4 + noise} 1\n'
        for t, noise in zip(range(-4, 5), residual, strict=True)
    )
    if full_rank:
        near_rows = full_rows
    if two_banks:
        (bank.parent / 'other.edi').write_text(
            bank.read_text().replace('data_experiment', 'data_other', 1)
        )
        public += (
            'loop_\n_sequential_fit_experiment.experiment_id\n'
            '_sequential_fit_experiment.file_pattern\nexperiment "*_a.xy"\nother "*_b.xy"\n'
        )
        for name, rows in [
            ('p0_a', near_rows),
            ('p1_a', full_rows),
            ('p0_b', full_rows),
            ('p1_b', full_rows),
        ]:
            (scan / (name + '.xy')).write_text(rows)
    else:
        public += '_sequential_fit.file_pattern "p?.xy"\n'
        (scan / 'p0.xy').write_text(near_rows)
        (scan / 'p1.xy').write_text(full_rows)
    analysis.write_text(public)
    return root


def start_scan(root, kind):
    source = series(root, two_banks=kind == 'bank', full_rank=True)
    analysis = source / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('_fitting_mode.type joint', '_fitting_mode.type sequential')
    )
    for path in (source / 'scan').glob('p1*.xy'):
        shift = 2 if path.name.endswith('_b.xy') else 1
        rows = [line.split() for line in path.read_text().splitlines()]
        path.write_text(
            ''.join(f'{axis} {float(value) + shift} {su}\n' for axis, value, su in rows)
        )
    return source


def fitted_start_scan(root, kind):
    source = start_scan(root, kind)
    chosen = 'p0.xy' if kind == 'resume' else ('p1_a.xy' if kind == 'bank' else 'p1.xy')
    if kind == 'resume':
        # A legacy Continue filled the earlier point after the later one. Neither row has a seed.
        legacy_results(source, [('p1.xy', 6, 0.44), ('p0.xy', 5, 0.44)], slope=True)
    else:
        edi.Project.load(source).analysis.fit()
    return select_scan_point(root, chosen)


def legacy_results(root, rows, *, slope=False):
    fields = [
        'file_path',
        'fit_result.reduced_chi_square',
        'fit_result.success',
        'fit_result.iterations',
        'experiment.background.1.coef',
        'experiment.background.1.coef.uncertainty',
    ]
    if slope:
        fields.extend(['experiment.background.2.coef', 'experiment.background.2.coef.uncertainty'])
    with (root / 'analysis/results.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow(fields)
        for file, value, su in rows:
            row = [f'scan/{file}', 0 if su == 0 else 1.7, 'True', 1, value, su]
            writer.writerow([*row, 2, 1.4] if slope else row)


def select_scan_point(root, chosen):
    analysis = root / 'analysis/analysis.edi'
    lines = [
        line
        for line in analysis.read_text().splitlines()
        if not line.startswith('_sequential_fit.template_file ')
    ]
    analysis.write_text('\n'.join([*lines, f'_sequential_fit.template_file {chosen}', '']))
    return edi.Project.load(root)


def parallel_scan(root, banks, *, count=4, parallel=2):
    linked = banks == 'linked'
    series(root, two_banks=linked, full_rank=True)
    analysis = root / 'analysis/analysis.edi'
    settings = analysis.read_text().replace(
        '_fitting_mode.type joint', '_fitting_mode.type sequential'
    )
    analysis.write_text(settings + f'\n_sequential_fit.parallel_fits {parallel}\n')
    scan = root / 'scan'
    first = scan / ('p0_a.xy' if linked else 'p0.xy')
    base = [line.split() for line in first.read_text().splitlines()]
    for index in range(count):
        for suffix, offset in (('_a', 0), ('_b', 4)) if linked else (('', 0),):
            (scan / f'p{index}{suffix}.xy').write_text(
                ''.join(
                    f'{axis} {float(value) + index + offset} {su}\n' for axis, value, su in base
                )
            )
    return root


def fitted_parallel_scan(root, stage, banks):
    parallel_scan(root, banks)
    edi.Project.load(root).analysis.fit()
    index = 1 if stage == 'first' else 3
    suffix = '_a' if banks == 'linked' else ''
    return select_scan_point(root, f'p{index}{suffix}.xy')


def _continue_input(root, banks):
    keys = tuple(f'p{index}' for index in range(8))
    parallel_scan(root, banks, count=len(keys), parallel=1)
    suffix = '' if banks == 'single' else '_a'
    select_scan_point(root, f'{keys[0]}{suffix}.xy')
    later = {
        file: file.read_bytes()
        for file in (root / 'scan').iterdir()
        if not file.name.startswith(keys[0])
    }
    for file in later:
        file.unlink()
    return keys, later


def legacy_continue_scan(root, banks):
    keys, later = _continue_input(root, banks)
    edi.Project.load(root).analysis.fit()
    for file, data in later.items():
        file.write_bytes(data)
    point_file = root / 'analysis/results.csv'
    fields, rows = joint.csv_rows(point_file)
    fields = [name for name in fields if not name.startswith('start.')]
    joint.write_rows(point_file, fields, [{name: row[name] for name in fields} for row in rows])
    return keys


def undo_scan(root):
    joint.generated_series(root, edi, keys=joint.POINTS[:2])
    edi.Project.load(root).analysis.fit()
    selected = joint.POINTS[1]
    points = root / 'analysis/results.csv'
    fields, rows = joint.csv_rows(points)
    row = next(row for row in rows if row['point'] == selected)
    # The fit establishes independent, finite covariance in both kinds of slot.
    # Author the fitted-zero case without relying on numerical roundoff in a noisy fit.
    shared = 'phase.cell.length_a'
    assert float(row[f'{shared}.uncertainty']) > 0, 'The shared cell is determined by the fit'
    row[f'{shared}.uncertainty'] = '0'
    scale = 'linked_structure.phase.scale'
    # The template and the first point share these values, so the second fit starts from them.
    # A saved row has the start of every parameter that was fitted. An empty one means held.
    starts = {
        f'start.{shared}': joint.CELLS[0],
        f'start.zeta.{scale}': joint.SCALES[0][0],
        f'start.alpha.{scale}': joint.SCALES[0][1],
    }
    for name, start in starts.items():
        assert abs(float(row[name]) / start - 1) < 0.005, f'The fit itself recorded {name}'
        row[name] = str(start)
    joint.write_rows(points, fields, rows)
    banks = root / 'analysis/results_experiments.csv'
    fields, rows = joint.csv_rows(banks)
    for row in rows:
        if row['point'] == selected:
            assert float(row[f'{scale}.uncertainty']) > 0, 'Each scale is determined by its bank'
            row[f'{scale}.uncertainty'] = '0'
    joint.write_rows(banks, fields, rows)
    (root / 'analysis/results-provenance.csv').unlink(missing_ok=True)
    return select_scan_point(root, f'{selected}_b5.xy')


def undetermined_without_starts(root):
    """The same fitted zeros in a results file written before starts were recorded."""
    undo_scan(root)
    points = root / 'analysis/results.csv'
    fields, rows = joint.csv_rows(points)
    fields = [name for name in fields if not name.startswith('start.')]
    joint.write_rows(points, fields, [{name: row[name] for name in fields} for row in rows])
    return edi.Project.load(root)


def _held_scale_input(root):
    joint.generated_series(root, edi, keys=joint.POINTS[:2])
    bank = root / 'experiments/1_alpha.edi'
    freed = bank.read_text()
    free = f'phase {joint.SCALES[0][1]}()'
    assert freed.count(free) == 1, 'The template frees the scale once'
    bank.write_text(freed.replace(free, free.removesuffix('()')))
    return bank, freed


def scale_freed_after_fit(root):
    """Fit both points with alpha's scale held, then free it without another fit."""
    bank, freed = _held_scale_input(root)
    edi.Project.load(root).analysis.fit()
    bank.write_text(freed)
    return select_scan_point(root, f'{joint.POINTS[1]}_b5.xy')


def _prepared_width_input(root):
    joint.base_project(root)
    (root / 'structures/phase.edi').write_text(joint.structure(free=False))
    for index, (bank, scale) in enumerate(zip(joint.BANKS, joint.SCALES[0], strict=True)):
        file = root / 'experiments' / f'{index}_{bank}.edi'
        # U is positive and V is zero, so a zero W can be previewed at these Bragg angles.
        profile = (
            file
            .read_text()
            .replace('broad_gauss_u 0\n', 'broad_gauss_u 0.12\n')
            .replace(f'phase {scale}()\n', f'phase {scale}\n')
        )
        if bank == 'zeta':
            profile = profile.replace('broad_gauss_w 0.15\n', 'broad_gauss_w 0.15()\n')
        file.write_text(profile)

    project = edi.Project.load(root)
    project.analysis.calculate()
    keys = ('p0', 'p1')
    for bank, suffix in zip(joint.BANKS, ('b5', 'b1'), strict=True):
        intensities = project.experiments[bank].data.intensity_calc
        # Both datasets use the authored W of 0.15, independently of any fit.
        measured = ''.join(
            f'{x:.17g} {y:.17g} 1\n' for x, y in zip(joint.GRID, intensities, strict=True)
        )
        for key in keys:
            (root / 'scan' / f'{key}_{suffix}.xy').write_text(measured)
    joint.declare_series(root, keys)


def prepared_width_scan(root):
    _prepared_width_input(root)
    edi.Project.load(root).analysis.fit()
    return select_scan_point(root, 'p1_b5.xy')


TERMINAL_BANK_CELLS = {
    'experiment': ('7.25', '0.25', '5.5'),
    'other': ('11.50', '0.375', '9.5'),
}


_TERMINAL_METRICS = (
    'fit_result.reduced_chi_square',
    'fit_result.success',
    'fit_result.iterations',
)
_TERMINAL_CONDITIONS = (
    'fit_result.descent',
    'fit_result.chi_square_tolerance',
    'fit_result.max_iterations',
    'fit_result.termination',
)
_TERMINAL_FACTORS = ('fit_result.r_p', 'fit_result.r_wp', 'fit_result.r_exp')
_TERMINAL_COEFFICIENTS = ('background.1.coef', 'background.2.coef')
_TERMINAL_PARAMETERS = tuple(
    name for column in _TERMINAL_COEFFICIENTS for name in (column, column + '.uncertainty')
)


def _terminal_coefficients(point, bank, kind):
    if point == 2:
        value, error, seed = TERMINAL_BANK_CELLS[bank]
    else:
        value, error, seed = '5' if bank == 'experiment' else '9', '0.44', '4'
    fitted = [value, error, '2', '1.4']
    if point == 2 and kind == 'refused':
        fitted[1] = fitted[3] = 'nan'
    return fitted, seed


def _terminal_bank_rows(root, kind):
    fields = [
        'point',
        'experiment',
        'file_path',
        'file_size',
        'file_modified',
        'fit_result.chi_square',
        'fit_result.n_data_points',
        *_TERMINAL_PARAMETERS,
        'linked_structure.structure.weight_fraction',
        'linked_structure.structure.weight_fraction.uncertainty',
        *_TERMINAL_FACTORS,
        'fit_result.r_bragg.structure',
    ]
    rows = []
    for point in (0, 2):
        for bank, suffix in (('experiment', 'a'), ('other', 'b')):
            file = root / 'scan' / f'p{point}_{suffix}.xy'
            stamp = 1_700_000_000_000_000_000
            os.utime(file, ns=(stamp, stamp))
            fitted, _seed = _terminal_coefficients(point, bank, kind)
            chi = 'nan' if point == 2 and kind == 'refused' else '12'
            rows.append([
                f'p{point}',
                bank,
                file.relative_to(root).as_posix(),
                file.stat().st_size,
                file.stat().st_mtime_ns,
                chi,
                9,
                *fitted,
                '1',
                'nan',
                '0.1',
                '0.2',
                '0.1',
                '0',
            ])
    with (root / 'analysis/results_experiments.csv').open('w', newline='') as stream:
        csv.writer(stream, lineterminator='\n').writerows([fields, *rows])


def terminal_history(root, kind, banks):
    """Author a retained terminal attempt and an earlier readable gap."""
    assert kind in {'max_iter_exhausted', 'no_accepted_step', 'refused'}, (
        'The authored row uses a termination word that a saved scan can hold'
    )
    parallel_scan(root, banks, count=3, parallel=1)
    linked = banks == 'linked'
    names = ('experiment', 'other') if linked else ('experiment',)
    fields = ['point' if linked else 'file_path', *_TERMINAL_METRICS]
    if not linked:
        fields.extend(f'experiment.{field}' for field in _TERMINAL_PARAMETERS)
    fields += [*_TERMINAL_CONDITIONS, *_TERMINAL_FACTORS]
    if not linked:
        fields.append('fit_result.r_bragg.structure')
    fields += [f'start.{bank}.{column}' for column in _TERMINAL_COEFFICIENTS for bank in names]
    rows = []
    for point in (0, 2):
        terminal = point == 2
        stopped = terminal and kind == 'refused'
        row = [
            f'p{point}' if linked else f'scan/p{point}.xy',
            'nan' if stopped else ('1.25' if terminal else '1.7'),
            'False' if terminal else 'True',
            '3' if terminal else '1',
        ]
        if not linked:
            row.extend(_terminal_coefficients(point, 'experiment', kind)[0])
        row.extend(['fast_descent', '0.0001', '60', kind if terminal else 'chi_converged'])
        row.extend(['0.1', '0.2', '0.1'] if linked else ['0.1', '0.2', '0.1', '0'])
        starts = [_terminal_coefficients(point, bank, kind)[1] for bank in names]
        rows.append([*row, *starts, *['2'] * len(names)])
    with (root / 'analysis/results.csv').open('w', newline='') as stream:
        csv.writer(stream, lineterminator='\n').writerows([fields, *rows])
    if linked:
        _terminal_bank_rows(root, kind)
    return root


def refused_export_scan(root):
    project = fitted_start_scan(root, 'prior')
    (root / 'scan/p2.xy').write_bytes((root / 'scan/p1.xy').read_bytes())
    history = root / 'analysis/results.csv'
    with history.open(newline='') as stream:
        reader = csv.DictReader(stream)
        fitted = list(reader)
        fields = reader.fieldnames
    attempted_seed = 'start.experiment.background.1.coef'
    if attempted_seed not in fields:
        fields.append(attempted_seed)
    refused = dict(fitted[-1])
    refused.update({
        attempted_seed: '73',
        'file_path': 'scan/p2.xy',
        'fit_result.reduced_chi_square': 'nan',
        'fit_result.success': 'False',
        'fit_result.termination': 'refused',
        'experiment.background.1.coef': '80',
    })
    with history.open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        writer.writerows([*fitted, refused])
    return project


def linked_refusal(root, *, saved):
    parallel_scan(root, 'linked')
    if saved:
        edi.Project.load(root).analysis.fit()
    analysis = root / 'analysis'
    settings = analysis / 'analysis.edi'
    settings.write_text(settings.read_text() + '\n_sequential_fit.template_file p1_a.xy\n')
    structure = root / 'structures/structure.edi'
    # Put the (100) reflection on the measured 40° sample in both banks.
    lattice = 1.54 / (2 * sin(radians(20)))
    structure.write_text(
        structure.read_text().replace('4.156885', str(lattice))
        + '\n_structure.calc_method pawley\n'
    )
    for bank in ('experiment', 'other'):
        experiment = root / f'experiments/{bank}.edi'
        experiment.write_text(
            experiment.read_text().replace('structure 0\n', 'structure 1\n')
            + '\nloop_\n_extracted_intensity.structure_id\n_extracted_intensity.index_h\n'
            '_extracted_intensity.index_k\n_extracted_intensity.index_l\n'
            '_extracted_intensity.f_squared\nstructure 1 0 0 9\n'
        )
    if not saved:
        return root
    results = analysis / 'results.csv'
    with results.open(newline='') as stream:
        reader = csv.DictReader(stream)
        refused = next(row for row in reader if row['point'] == 'p1')
        fields = reader.fieldnames
    refused.update({
        'fit_result.reduced_chi_square': 'nan',
        'fit_result.success': 'False',
        'fit_result.iterations': '0',
        'fit_result.termination': 'refused',
    })
    with results.open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        writer.writerow(refused)
    (analysis / 'results-provenance.csv').unlink(missing_ok=True)
    banks = analysis / 'results_experiments.csv'
    with banks.open(newline='') as stream:
        reader = csv.DictReader(stream)
        rows = [row for row in reader if row['point'] == 'p1']
        fields = reader.fieldnames
    for row in rows:
        row['background.1.coef'] = '80' if row['experiment'] == 'experiment' else '90'
        row['background.1.coef.uncertainty'] = 'nan'
    with banks.open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        writer.writerows(rows)
    (analysis / 'results_intensities.csv').write_text(
        'point,experiment,structure,h,k,l,f_squared,f_squared_su\n'
        'p1,experiment,structure,1,0,0,800,0.3\np1,other,structure,1,0,0,900,0.3\n'
    )
    (analysis / 'results_intensity_counts.csv').write_text(
        'point,experiment,structure,rows\np1,experiment,structure,1\np1,other,structure,1\n'
    )
    return root


def fixed_scan(root):
    series(root)
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('_fitting_mode.type joint', '_fitting_mode.type sequential')
    )
    structure = root / 'structures/structure.edi'
    structure.write_text(
        structure
        .read_text()
        .replace('P m -3 m', 'P 1')
        .replace(
            '_cell.length_b 4.156885',
            '_cell.length_b 4.156885\n_edi_cell.length_b_uncertainty 0.2',
        )
    )
    return root


def set_fixed_rows(root):
    """Supply the fixed cell lengths recorded with the two sets of observations."""
    history = root / 'analysis/results.csv'
    with history.open(newline='') as stream:
        read = csv.DictReader(stream)
        fields = [*read.fieldnames, 'input.' + ROW_PATH]
        points = list(read)
    for point, length in zip(points, (5, 6), strict=True):
        point['input.' + ROW_PATH] = str(length)
    with history.open('w', newline='') as stream:
        writer = csv.DictWriter(stream, fieldnames=fields)
        writer.writeheader()
        writer.writerows(points)


def fitted_point_project(root, kind):
    source = fixed_scan(root) if kind == 'fixed' else series(root, two_banks=True)
    project = edi.Project.load(source)
    fit = project.analysis.fit()
    if kind == 'fixed':
        history = root / 'analysis/results.csv'
        with history.open(newline='') as stream:
            fields = next(csv.reader(stream))
        assert ROW_PATH not in fields, (
            'The recorded length is a fixed input, not a fitted parameter'
        )
        set_fixed_rows(root)
        project.analysis.template_file = 'p1.xy'
        settings = root / 'analysis/analysis.edi'
        text = settings.read_text()
        if '_sequential_fit.template_file' not in text:
            settings.write_text(text + '\n_sequential_fit.template_file p1.xy\n')
    else:
        assert fit._rank_deficiency == 1, 'The first bank drops one direction at the earlier point'
    return project


def project_files(case):
    with TemporaryDirectory() as work:
        root = Path(work) / case
        if case in {'series', 'full-rank'}:
            series(root, full_rank=case == 'full-rank')
        elif case.startswith('start-'):
            start_scan(root, case.removeprefix('start-'))
        elif case in {'export', 'export-refused', 'report-refused'}:
            start_scan(root, 'prior')
        elif case.startswith('parallel-'):
            parallel_scan(root, case.rsplit('-', 1)[-1])
        elif case.startswith('terminal-'):
            kind, banks = case.removeprefix('terminal-').rsplit('-', 1)
            terminal_history(root, kind, banks)
        elif case.startswith('continue-'):
            _continue_input(root, case.removeprefix('continue-'))
        elif case == 'undo-scan':
            joint.generated_series(root, edi, keys=joint.POINTS[:2])
        elif case == 'prepared-width':
            _prepared_width_input(root)
        elif case == 'refused':
            parallel_scan(root, 'linked')
        elif case.startswith('correlation-rank-'):
            mode, deficient = case.removeprefix('correlation-rank-').split('-', 1)
            correlation_scan(root, mode, deficient)
        else:
            build = {
                'rowless-other-file': rowless_other_file,
                'two-banks': partial(series, two_banks=True),
                'fixed': fixed_scan,
                'held-scale': _held_scale_input,
            }.get(case)
            if build is None:
                return {}
            build(root)
        return {
            p.relative_to(root).as_posix(): p.read_bytes() for p in root.rglob('*') if p.is_file()
        }


def correlation_scan(root, mode, deficient):
    """Two disjoint linear segments, with only the first segment able to lose rank."""

    def observations(point):
        # Of rows with the same x a scan keeps the first, so the four rows at the midpoint are
        # a ten-millionth of a degree apart: too little to tell the two ends of the segment apart.
        x = [30 + step * 1e-7 for step in (-3, -1, 1, 3)]
        if deficient != f'p{point}':
            x = [24, 28, 32, 36]
        # Unit errors and (1,-1,-1,1) residuals are orthogonal to each segment.
        # The first segment is flat. The second has endpoints 7+i and 9+i.
        noise = [1, -1, -1, 1]
        return (
            [*x, 64, 68, 72, 76],
            [
                *(5 + n for n in noise),
                *(7 + point + 2 * t + n for t, n in zip((0.2, 0.4, 0.6, 0.8), noise, strict=True)),
            ],
        )

    grid, measured = observations(0)
    background_project(
        root, {'project': 'pd-neut-cwl-linear', 'type': 'line-segment'}, grid, measured
    )
    bank = root / 'experiments/experiment.edi'
    tag = '_background.intensity\n'
    before, after = bank.read_text().split(tag, 1)
    bank.write_text(
        before.replace('_background.position\n', '_background.id\n_background.position\n')
        + tag
        + 'a 20 5()\nb 40 5()\nc 60 7()\nd 80 9()\n\n'
        + after.split('\n\n', 1)[1]
    )
    analysis = root / 'analysis/analysis.edi'
    settings = analysis.read_text().replace(
        '_fitting_mode.type single', f'_fitting_mode.type {mode}'
    )
    settings += '_sequential_fit.data_dir scan\n_sequential_fit.file_pattern "p?.xy"\n'
    if deficient == 'p1':
        settings += '_sequential_fit.template_file p1.xy\n'
    analysis.write_text(settings)
    (root / 'scan').mkdir()
    for point in (0, 1):
        angles, intensities = observations(point)
        (root / f'scan/p{point}.xy').write_text(
            ''.join(f'{x:.17g} {y:.17g} 1\n' for x, y in zip(angles, intensities, strict=True))
        )
    return root


def scan_history(root, *, mode='single'):
    """Distinguish template, scan rows and the standalone fit's admitted start."""
    series(root)
    scan = root / 'scan'
    p0, p1 = scan / 'p0.xy', scan / 'p1.xy'
    near, independent = p0.read_bytes(), p1.read_bytes()
    p0.write_bytes(independent)
    p1.write_bytes(near)

    bank = root / 'experiments/experiment.edi'
    bank.write_text(bank.read_text().replace('1 0 4()', '1 0 3.75(12)'))
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace(
            '_fitting_mode.type joint',
            f'_fitting_mode.type {mode}',
        )
        + '_sequential_fit.template_file p0.xy\n'
        '\nloop_\n_fit_parameter.id\n_fit_parameter.start_value\n'
        '_fit_parameter.start_uncertainty\nexperiment.background.1 2.5 0.0625\n'
    )
    legacy_results(root, [('p0.xy', 13, 0.375), ('p1.xy', 17, 0.25)], slope=True)
    path = root / 'analysis/results.csv'
    fields, points = joint.csv_rows(path)
    fields.append('start.experiment.background.1.coef')
    for point, start in zip(points, (5.5, 6.25), strict=True):
        point[fields[-1]] = str(start)
    joint.write_rows(path, fields, points)
    return root


def rowless_other_file(root):
    scan_history(root)
    (root / 'analysis/results.csv').unlink()
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(analysis.read_text().replace('template_file p0.xy', 'template_file p1.xy'))
    return root


HISTORICAL_FITTED = """loop_
_fit_parameter.id
_fit_parameter.start_value
_fit_parameter.start_uncertainty
_fit_parameter.start_tied
_fit_parameter.fitted
experiment.background.1 4 . . true
experiment.background.2 1 . . true
"""
# The fit's own list names what it varied; `?` is an s.u. the data did not determine (ADR-0092).
CURRENT_FITTED = """loop_
_fit_parameter.id
_fit_parameter.start_value
_fit_parameter.start_uncertainty
_fit_parameter.start_tied
experiment.background.1 4 . .
experiment.background.2 1 . .

loop_
_fit_result_parameter.id
_fit_result_parameter.value
_fit_result_parameter.uncertainty
experiment.background.1.coef 5 ?
experiment.background.2.coef 1 ?
"""


def authored_single_rank_record(root, *, historical=False):
    rowless_other_file(root)
    bank = root / 'experiments/experiment.edi'
    bank.write_text(bank.read_text().replace('1 0 3.75(12)', '1 0 5()'))
    record = root / 'analysis/analysis.edi'
    settings = record.read_text().split('\nloop_\n_fit_parameter.id', 1)[0]
    message = '"done (p0.xy)"' if historical else 'done'
    # The two near-dependent columns can have a fitted value and no defined s.u.
    record.write_text(
        settings
        + f"""
_fit_result.result_kind deterministic
_fit_result.scope single
_fit_result.success true
_fit_result.exit_reason done
_fit_result.message {message}

{HISTORICAL_FITTED if historical else CURRENT_FITTED}"""
    )
    return root


def scan_projection(root, event):
    scan_history(root)
    path = root / 'analysis/results.csv'
    fields, points = joint.csv_rows(path)
    if event == 'fixed':
        fields = [
            name
            for name in fields
            if not name.endswith(('background.1.coef', 'background.1.coef.uncertainty'))
        ]
        fixed = 'input.experiment.background.1.coef'
        fields.append(fixed)
        points[0][fixed] = '19.5'
        joint.write_rows(path, fields, [{name: points[0][name] for name in fields}])
    elif event == 'fallback':
        joint.write_rows(path, fields, points[1:])
    return root


def scan_pending_history(root, kind):
    """Keep row, template and pending value distinct, including the series-wide start."""
    if kind == 'named':
        return scan_projection(root, 'pending')
    scan_history(root, mode='joint')
    structure = root / 'structures/structure.edi'
    structure.write_text(
        structure.read_text().replace('_cell.length_a 4.156885', '_cell.length_a 4.156885()')
    )
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text()
        + '\nloop_\n_parametric_fit_shared.parameter_unique_name\nstructure.cell.length_a\n'
    )
    results = root / 'analysis/results.csv'
    fields, points = joint.csv_rows(results)
    shared = 'structure.cell.length_a'
    columns = [shared, f'start.{shared}', f'{shared}.uncertainty']
    for row, cells in zip(
        points, [('4.16', '4.14', '0.025'), ('4.18', '4.125', '0.045')], strict=True
    ):
        row.update(zip(columns, cells, strict=True))
    joint.write_rows(results, fields + columns, points)
    return root
