"""Every value a fit has varied stands with its uncertainty in a results file (edi ADR-0026)."""

import csv
import math
import re
import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures import results_columns

OLDER = Path(__file__).resolve().parents[2] / 'fixtures/results_columns_projects'
LISTED = re.compile(
    r'^_fit_result_parameter\.id\n_fit_result_parameter\.value\n'
    r'_fit_result_parameter\.uncertainty\n((?:(?!_|loop_|\n).+\n?)+)',
    re.MULTILINE,
)


def table(path):
    with path.open(newline='') as source:
        return list(csv.DictReader(source))


def varied(directory):
    """The fit's own list: what it varied, each with the value and uncertainty it gave."""
    found = LISTED.search((directory / 'analysis/analysis.edi').read_text())
    assert found, 'The saved project lists what its fit varied'
    return {row.split()[0]: row.split()[1:] for row in found[1].splitlines()}


def cells(directory, name):
    """A value and its uncertainty in every row that should hold them; None without the column."""
    # A column leaves `calib_` out of the name of an instrument value.
    name = name.replace('.instrument.calib_', '.instrument.')
    block, own = name.split('.', 1)
    second = directory / 'analysis/results_experiments.csv'
    rows, column = table(directory / 'analysis/results.csv'), name
    if second.is_file():
        of_experiment = [row for row in table(second) if row['experiment'] == block]
        if of_experiment:
            rows, column = of_experiment, own
    assert rows, 'The fit wrote its results'
    return [(row.get(column), row.get(f'{column}.uncertainty')) for row in rows]


@pytest.fixture(scope='module')
def fits(tmp_path_factory):
    """The fit of each case, made once for its two tests."""
    made = {}

    def fit_of(case):
        if case not in made:
            made[case] = fitted(tmp_path_factory.mktemp('fits'), case)
        return made[case]

    return fit_of


def fitted(folder, case):
    directory = results_columns.project(folder, case)
    project = edi.Project.load(directory)
    project.analysis.fit()
    project.save()
    names = varied(directory)
    for wanted in results_columns.CASES[case][3] if case in results_columns.CASES else ():
        assert any(name.endswith(wanted) for name in names), f'The fit varied {wanted}: {names}'
    return directory, names


@pytest.mark.parametrize('case', results_columns.CASES)
def test_a_fit_writes_every_value_it_varied(fits, case):
    directory, names = fits(case)
    wrong = {}
    for name, (value, uncertainty) in names.items():
        for written, spread in cells(directory, name):
            known = uncertainty != '?'
            same = bool(written) and float(written) == float(value)
            if not same or spread is None or (known and float(spread or 0) != float(uncertainty)):
                wrong[name] = (written, spread), (value, uncertainty)
    assert not wrong, f'Results files without a value the fit varied, or with another: {wrong}'


@pytest.mark.parametrize('case', results_columns.CASES)
def test_a_scan_writes_every_value_it_varied(tmp_path, fits, case):
    _, names = fits(case)
    scan = results_columns.project(tmp_path, f'scan-{case}')
    project = edi.Project.load(scan)
    project.analysis.fit()
    if case.startswith('crystal-'):
        # Before: results of a scan of crystals. After: a scan reads patterns alone, so it names
        # each file of reflections with the reason and writes no results.
        refused = dict(project._scan_notes()['refused'])
        assert set(refused) == {'01.hkl', '02.hkl'}, f'The scan names both files: {refused}'
        assert all('expected `x y [sy]`' in why for why in refused.values()), refused
        assert not (scan / 'analysis/results.csv').exists(), 'Nothing was fitted'
        return
    wrong = {}
    for name, (_, uncertainty) in names.items():
        rows = cells(scan, name)
        assert len(rows) == 2, 'The scan has a row for each of its two files'
        for written, spread in rows:
            known = uncertainty == '?' or (spread and math.isfinite(float(spread)))
            if not written or spread is None or not known:
                wrong[name] = written, spread
    assert not wrong, f'Scan results without a value its fits varied: {wrong}'


@pytest.mark.parametrize('run', ['fit', 'scan'])
@pytest.mark.parametrize('case', results_columns.MARKED)
def test_only_a_varied_value_has_a_column(tmp_path, fits, case, run):
    directory, names = fits(case)
    ending = results_columns.MARKED[case][1]
    varied_it = any(name.endswith(ending) for name in names)
    assert case != 'idle-mixing' or not varied_it, 'A size of one number leaves its mixing out'
    if run == 'scan':
        directory = results_columns.project(tmp_path, f'scan-{case}')
        edi.Project.load(directory).analysis.fit()
    header = {
        column for path in directory.glob('analysis/results*.csv') for column in table(path)[0]
    }
    assert any(column.endswith('.scale') for column in header), 'The results have their columns'
    has_it = any(column.removesuffix('.uncertainty').endswith(ending) for column in header)
    assert has_it == varied_it, (
        f'{ending} marked free in the file has a column only when the fit varied it: {header}'
    )


def test_older_results_without_the_columns_open(tmp_path):
    directory = tmp_path / 'older'
    shutil.copytree(OLDER / 'fitted-26.21-crystal-extinction', directory)
    results = [directory / f'analysis/{name}.csv' for name in ('results', 'results_experiments')]
    before = [path.read_bytes() for path in results]
    assert not any(b'extinction' in text for text in before), 'The older files lack the columns'
    names = varied(directory)
    project = edi.Project.load(directory)
    project.calculate()
    extinction = {one.name: one.value for one in project.parameters if one.free}
    for name, (value, _) in names.items():
        assert extinction[name.rsplit('.', 1)[1]] == pytest.approx(float(value)), (
            f'{name} keeps its fitted value'
        )
    project.save()
    assert [path.read_bytes() for path in results] == before, (
        'Opening and saving leaves the older results as they are'
    )
    assert varied(directory) == names, 'The list of what the fit varied stays'
