"""Authored observations for series and selected-point result projections."""

import csv
from pathlib import Path
from tempfile import TemporaryDirectory

import edi

from tests.fixtures.rank_deficiency.lifecycles import materialize as linear

ROW_PATH = 'structure.cell.length_b'


def series(root, *, two_banks=False):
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
        if case == 'series':
            series(root)
        elif case == 'two-banks':
            series(root, two_banks=True)
        elif case == 'fixed':
            fixed_scan(root)
        else:
            return {}
        return {
            p.relative_to(root).as_posix(): p.read_bytes() for p in root.rglob('*') if p.is_file()
        }
