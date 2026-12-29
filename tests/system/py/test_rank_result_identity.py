"""A whole-series consumer associates each rank warning with its own uncertainty."""

import csv
import json
import math
import re
from itertools import combinations
from pathlib import Path

import edi
import pytest
from edi import __main__ as cli

from tests.fixtures.rank_deficiency.selected_points import (
    TERMINAL_BANK_CELLS,
    correlation_scan,
    series,
    start_scan,
    terminal_history,
)
from tests.fixtures.report_units.iucr_reference import rounded_correlation
from tests.integration.py.test_parameter_correlations import correlations
from tests.system.py.test_tutorial_display_tables import document

COEFFICIENTS = ('background[1].coef', 'background[2].coef')
ENGINE_LABELS = ('background[0]', 'background[1]')
POINT = re.compile(r'(?<!\w)p0(?!\w)')
TERMINAL = (math.sqrt(12 / (7 * 9)), math.sqrt((12 / 7) * (64 / 60)))


def check_correlation_scan_values(path, names, deficient):
    with path.open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    assert [Path(row['file_path']).name for row in rows] == ['p0.xy', 'p1.xy']
    for point, row in enumerate(rows):
        assert row['fit_result.success'].casefold() == 'true'
        values = [float(row[name]) for name in names]
        uncertainties = [float(row[name + '.uncertainty']) for name in names]
        if deficient == f'p{point}':
            assert sum(values[:2]) == pytest.approx(10), 'The midpoint determines their sum'
            assert all(math.isnan(error) for error in uncertainties[:2])
            values, uncertainties = values[2:], uncertainties[2:]
            expected_values = [7 + point, 9 + point]
        else:
            expected_values = [5, 5, 7 + point, 9 + point]
        assert values == pytest.approx(expected_values)
        # SSE=8 and 4 residual degrees of freedom give variance 2. Each
        # determined segment has inverse normal-matrix diagonal 1.5.
        assert uncertainties == pytest.approx([math.sqrt(3)] * len(values), abs=0.1)


@pytest.mark.parametrize('mode', ['independent', 'sequential'])
@pytest.mark.parametrize('deficient', ['p0', 'p1', 'none'], ids=['first', 'later', 'determined'])
def test_scan_saves_only_numeric_correlations_and_reopens_all_results(tmp_path, mode, deficient):
    source = correlation_scan(tmp_path / f'correlation-rank-{mode}-{deficient}', mode, deficient)
    project = edi.Project.load(source)
    project.analysis.fit()
    history = 'analysis/results.csv'
    names = [f'experiment.background.{label}.intensity' for label in 'abcd']
    check_correlation_scan_values(source / history, names, deficient)
    template = 'p1.xy' if deficient == 'p1' else 'p0.xy'
    columns = names if deficient == 'none' else names[2:]
    # Each intact segment has r=-0.8/1.2. The two segments have disjoint support.
    within_segment = {tuple(names[:2]), tuple(names[2:])}
    expected = [
        {
            'id': str(index),
            'source_kind': 'deterministic',
            'parameter_unique_name_i': first,
            'parameter_unique_name_j': second,
            'correlation': rounded_correlation(-2 / 3 if (first, second) in within_segment else 0),
            'file_path': template,
        }
        for index, (first, second) in enumerate(combinations(columns, 2), 1)
    ]
    saved = tmp_path / 'saved'
    project.save_as(saved)
    analysis = 'analysis/analysis.edi'
    assert correlations((saved / analysis).read_text()) == expected, (
        'The complete template correlation loop contains exactly the numeric pairs'
    )
    reopened = edi.Project.load(saved)
    reopened._scan_notes()
    roundtrip = tmp_path / 'roundtrip'
    reopened.save_as(roundtrip)
    assert (
        (roundtrip / history).read_bytes()
        == (saved / history).read_bytes()
        == (source / history).read_bytes()
    ), 'Both dataset rows retain each value and uncertainty, including unavailable s.u.'
    assert correlations((roundtrip / analysis).read_text()) == expected, (
        'Reopening and saving again preserves the correlation identities and coefficients exactly'
    )


def check_point(point, *, deficient):
    labels = sorted(point['values'])
    assert labels == sorted(point['uncertainty']), (
        'Each point supplies its fitted values and uncertainties under matching identities'
    )
    assert len(labels) == 2, 'Each point contributes exactly two coefficients to the fit'
    assert point['rank_deficiency'] == int(deficient), 'The rank belongs to the measured point'
    assert sorted(point['undetermined_columns']) == (labels if deficient else []), (
        'The rank labels contain exactly the null participants of this point'
    )
    values = [point['values'][name] for name in labels]
    errors = [point['uncertainty'][name] for name in labels]
    if deficient:
        assert all(math.isnan(error) for error in errors), (
            'Both coefficients of the near-singular point have unavailable uncertainties'
        )
        assert sum(values) == pytest.approx(7, abs=2e-4), (
            'The near-singular design preserves the identifiable coefficient sum'
        )
    else:
        assert values == pytest.approx([5, 2]), 'The full-rank point keeps its two fitted values'
        assert errors == pytest.approx(TERMINAL), (
            'The full-rank point keeps its analytic covariance'
        )


def machine_points(project, result, rank):
    record = dict(
        row.split('=', 1)
        for row in edi.machine_report(project, result, edi.VerbosityEnum.FULL).splitlines()
    )
    assert record['rank_deficiency'] == str(rank), (
        'The machine record carries the whole-series rank'
    )
    assert record['n_free'] == '4', 'Two points with two coefficients give four free parameters'
    assert not any(key.startswith('param.') for key in record), (
        'The wire record contains each free column once in its own point'
    )
    points = []
    for index in range(2):
        prefix = f'point.{index}.'
        names = record[prefix + 'undetermined_columns']
        points.append({
            'point': record[prefix + 'file'],
            'rank_deficiency': int(record[prefix + 'rank_deficiency']),
            'undetermined_columns': [] if names == 'none' else names.split(','),
            'values': {
                label: float(record[f'{prefix}param.{label}.value']) for label in ENGINE_LABELS
            },
            'uncertainty': {
                label: float(record[f'{prefix}param.{label}.uncertainty'])
                for label in ENGINE_LABELS
            },
        })
    return points


def check_series(project, result, surface, *, deficient):
    if surface == 'python':
        points = result._series_points
        assert not result._undetermined_columns, (
            'The pre-existing Python view only describes the determined terminal point'
        )
        assert result.values == points[1]['values'], (
            'The terminal Python value map agrees with the same typed point'
        )
        assert result.uncertainty == points[1]['uncertainty'], (
            'The terminal Python uncertainty map agrees with the same typed point'
        )
    else:
        points = machine_points(project, result, int(deficient))
    assert [point['point'] for point in points] == ['p0.xy', 'p1.xy'], (
        'Both typed results preserve their measured filename and order'
    )
    check_point(points[0], deficient=deficient)
    check_point(points[1], deficient=False)


@pytest.mark.parametrize('surface', ['python', 'machine', 'text', 'cli-text'])
def test_whole_series_points_and_numeric_uncertainties_agree(tmp_path, capsys, surface):
    source = series(tmp_path / 'series')
    if surface == 'cli-text':
        assert (
            cli.main(['fit', str(source), '--dry', '--report', 'human', '--verbosity', 'full'])
            == 0
        ), 'The CLI completes the two-point fit'
        check_text_table(capsys.readouterr().out)
        return
    project = edi.Project.load(source)
    result = project.analysis.fit()
    assert result._rank_deficiency == 1, 'There is one dropped direction across these two points'
    if surface == 'text':
        check_text_table(edi.parameter_table(result, project))
    else:
        check_series(project, result, surface, deficient=True)


def check_text_table(text):
    lines = text.splitlines()
    header = next(
        row for row in lines if all(cell in row for cell in ('parameter', 'start', 'change'))
    )
    rows = [row for row in lines if 'background' in row and 'coef' in row]
    warned = [row for row in rows if 'undetermined' in row.casefold()]
    assert len(warned) == 2, 'The table labels both unavailable point uncertainties'
    assert re.search(r'\(4 free\)', text), 'The text heading counts all four fitted coefficients'
    assert all(POINT.search(row) for row in warned), (
        'The warning rows show the earlier filename distinctly from the terminal coefficients'
    )
    start_end = header.index('start') + len('start')
    change_start = header.index('change')
    assert all(not row[start_end - 13 : start_end].strip() for row in warned), (
        'An earlier point without a recorded start has a blank Start field'
    )
    assert all(not row[change_start:].strip() for row in warned), (
        'An unavailable Start leaves Change blank'
    )
    for coefficient, terminal_su in zip(COEFFICIENTS, TERMINAL, strict=True):
        determined = [row for row in rows if coefficient in row and row not in warned]
        assert len(determined) == 1, 'The terminal point retains its own fitted coefficient'
        value_end = header.index('value') + len('value')
        su_end = header.index('s.u.') + len('s.u.')
        assert float(determined[0][value_end:su_end]) == pytest.approx(terminal_su, abs=0.07), (
            'The terminal coefficient keeps the closed-form uncertainty at text precision'
        )


@pytest.mark.parametrize('surface', ['python', 'machine'])
def test_full_rank_series_keeps_both_points_and_counts_each_coefficient_once(tmp_path, surface):
    project = edi.Project.load(series(tmp_path / 'full-rank', full_rank=True))
    result = project.analysis.fit()
    assert result._rank_deficiency == 0, 'Both authored point designs have full rank'
    check_series(project, result, surface, deficient=False)


@pytest.mark.parametrize('surface', ['python', 'cli'])
def test_series_text_does_not_invent_terminal_start(tmp_path, capsys, surface):
    source = series(tmp_path / 'full-rank', full_rank=True)
    if surface == 'cli':
        assert (
            cli.main(['fit', str(source), '--dry', '--report', 'human', '--verbosity', 'full'])
            == 0
        ), 'The CLI completes the full-rank series'
        text = capsys.readouterr().out
    else:
        project = edi.Project.load(source)
        text = edi.parameter_table(project.analysis.fit(), project)
    lines = text.splitlines()
    header = next(
        row for row in lines if all(cell in row for cell in ('parameter', 'start', 'change'))
    )
    end_start = header.index('start') + len('start')
    end_value = header.index('value') + len('value')
    change_start = header.index('change')
    for coefficient, template, fitted in zip(COEFFICIENTS, (4, 1), (5, 2), strict=True):
        terminal = [row for row in lines if coefficient in row and not POINT.search(row)]
        assert len(terminal) == 1, 'The independently determined terminal coefficient is printed'
        row = terminal[0]
        assert float(row[end_start:end_value]) == pytest.approx(fitted), (
            'The terminal Value column holds the independently fitted coefficient'
        )
        assert fitted != template, 'This design moves the coefficient from its template seed'
        assert not row[end_start - 13 : end_start].strip(), (
            'The text result leaves Start blank when it has no recorded start for the coefficient'
        )
        assert not row[change_start:].strip(), (
            'The text result leaves Change blank without a start'
        )


def test_scan_text_shows_saved_terminal_seed_and_change(tmp_path):
    source = start_scan(tmp_path / 'start-prior', 'prior')
    project = edi.Project.load(source)
    text = edi.parameter_table(project.analysis.fit(), project)
    lines = text.splitlines()
    header = next(
        row for row in lines if all(cell in row for cell in ('parameter', 'start', 'change'))
    )
    end_start = header.index('start') + len('start')
    end_value = header.index('value') + len('value')
    start_change = header.index('change')
    coefficient = next(row for row in lines if COEFFICIENTS[0] in row)
    start, value, change = (
        coefficient[end_start - 13 : end_start].strip(),
        coefficient[end_start:end_value].strip(),
        coefficient[start_change:].strip(),
    )
    assert float(value) == pytest.approx(6), 'The terminal point fits its authored coefficient'
    assert start and float(start) == pytest.approx(6), (
        'The text table shows the terminal seed determined by its linear observations'
    )
    assert not change, 'The independently determined seed equals the fitted coefficient'


@pytest.mark.parametrize(
    ('kind', 'banks', 'status'),
    [
        ('max_iter_exhausted', 'linked', 'max_iter'),
        ('no_accepted_step', 'linked', 'no_step'),
        pytest.param('refused', 'linked', 'unavailable', id='refused-linked-refused'),
        pytest.param('refused', 'single', 'unavailable', id='refused-single-refused'),
    ],
)
def test_continue_reports_the_retained_terminal_outcome(tmp_path, kind, banks, status):
    root = terminal_history(tmp_path / f'terminal-{kind}-{banks}', kind, banks)
    project = edi.Project.load(root)
    published = []
    result = project.analysis.fit(on_file_complete=published.append)
    assert [Path(event.file_name).stem for event in published] == ['p1'], (
        'Continue fits only the earlier gap before the retained terminal attempt'
    )
    machine = dict(
        line.split('=', 1)
        for line in edi.machine_report(project, result, edi.VerbosityEnum.FULL).splitlines()
    )
    text = edi.parameter_table(result, project)
    assert not result.converged, 'Continue returns the non-converged terminal outcome'
    assert result.iterations == 3, 'The terminal result retains the three recorded solver steps'
    if kind == 'refused':
        point_column = 'point' if banks == 'linked' else 'file_path'
        with (root / 'analysis/results.csv').open(newline='') as stream:
            terminal = next(
                row for row in csv.DictReader(stream) if Path(row[point_column]).stem == 'p2'
            )
        assert (terminal['fit_result.success'], terminal['fit_result.termination']) == (
            'False',
            'refused',
        ), 'The saved terminal scan row remains an unsuccessful refusal'
        assert not any('background[' in row for row in text.splitlines()), (
            'The terminal text table shows no fallback coefficients as fitted'
        )
        assert not result.values and not result.uncertainty, (
            'The refused terminal outcome publishes no fitted values or uncertainties'
        )
        assert machine['n_free'] == '0', (
            'The refused terminal machine report lists no fitted slots'
        )
    else:
        assert result.reduced_chi_square == pytest.approx(1.25), (
            'The finite non-converged point keeps the terminal statistic'
        )
        assert machine['n_free'] == '4', 'The finite non-converged point keeps its fitted slots'
        header = next(row for row in text.splitlines() if 'parameter' in row and 's.u.' in row)
        end_start = header.index('start') + len('start')
        end_value = header.index('value') + len('value')
        end_su = header.index('s.u.') + len('s.u.')
        for bank, (value, error, seed) in TERMINAL_BANK_CELLS.items():
            path = f'experiments[{bank}].background[1].coef'
            row = next(row for row in text.splitlines() if path in row)
            observed = (
                float(row[end_start:end_value].strip()),
                float(row[end_value:end_su].strip()),
                float(row[end_start - 13 : end_start].strip()),
            )
            assert observed == pytest.approx(tuple(map(float, (value, error, seed))), abs=0.01), (
                f'The finite terminal {bank} keeps its fitted value, uncertainty and start'
            )
    assert machine['status'] == status, (
        'The terminal report uses the public status for the retained outcome'
    )


def test_ranked_scan_renders_comparison_and_undetermined_pair(tmp_path):
    source = correlation_scan(tmp_path / 'correlation-rank-sequential-p0', 'sequential', 'p0')
    project = edi.Project.load(source)
    project.analysis.fit()
    project.report.html_offline = False
    report = document(project.report.as_html(excluded=['data', 'reflections']))
    chart = json.loads(report.select_one('script#edi-report-model').string)['correlations']
    labels = [f'experiment.background.{name}.intensity' for name in 'abcd']
    assert chart['labels'] == labels, 'The matrix keeps the four authored parameter labels'
    # The disjoint last segment has correlation -2/3. All other pairs
    # touch a null participant, so every other lower cell is missing.
    assert [i for i, value in enumerate(chart['values']) if value is not None] == [14], (
        'Only the pair from the disjoint segment has a numeric correlation'
    )
    assert chart['values'][14] == pytest.approx(-2 / 3), (
        'The surviving pair keeps the disjoint segment correlation'
    )

    correlations_view = document(project.display.fit.correlations())
    rendered = correlations_view.select('table.correlations tbody td')
    assert [cell.get_text(strip=True) for cell in rendered] == [
        '-0.67' if i == 14 else '' for i in range(16)
    ], 'The notebook shows one numeric lower cell and leaves unavailable cells blank'
    results = document(project.display.fit.results())
    # At p0 all four points of the first segment are at one angle: a and b share one direction.
    assert (
        'background point at 20°, background point at 40°. '
        'The data cannot separate them, so at least one of them must be fixed.'
    ) in results.get_text(' ', strip=True), (
        'The fitted project names the pair in its rank legend beside the Comparison view'
    )
    view = project.display.pattern_comparison(
        'experiment',
        x=[24, 28, 32],
        reference=[1, 4, 9],
        candidate=[2, 3, 9],
        reference_label='Authored reference',
        candidate_label='Authored candidate',
    )
    figure = document(view).select_one('.comparison-figure')
    assert json.loads(figure['data-comparison']) == {
        'x': [24, 28, 32],
        'reference': {'name': 'Authored reference', 'y': [1, 4, 9]},
        'candidate': {'name': 'Authored candidate', 'y': [2, 3, 9]},
        'difference': {'name': 'Difference', 'y': [1, -1, 0]},
    }, 'Comparison preserves the authored x grid, labels, curves and difference'
