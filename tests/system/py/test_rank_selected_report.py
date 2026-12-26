"""Rendered scan reports follow the selected point and its saved measurements."""

import csv
import json
import re
import shutil
from pathlib import Path

import edi
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.rank_deficiency.selected_points import (
    authored_single_rank_record,
    fitted_point_project,
    refused_export_scan,
    rowless_other_file,
    scale_freed_after_fit,
    scan_history,
    select_scan_point,
    terminal_history,
    undetermined_without_starts,
)
from tests.integration.py.test_parameter_table_notation import HEADERS
from tests.system.py.test_tutorial_display_tables import document, named_table

FIT_HEADERS = [
    '#',
    'datablock',
    'category',
    'entry',
    'parameter',
    'units',
    'start',
    'value',
    's.u.',
    'change',
]


def table_rows(table):
    return [
        [cell.get_text('', strip=True) for cell in row.find_all('td', recursive=False)]
        for row in table.select('tbody tr')
    ]


def check_report_start_and_change(project, kind):
    project.report.html_offline = False
    notebook = project.display.fit.results()
    block = 'other' if kind == 'bank' else 'experiment'
    expected_value = {'prior': 6, 'bank': 7, 'resume': 5}[kind]
    for report in (BeautifulSoup(notebook.html, 'html.parser'), document(notebook)):
        rows = table_rows(named_table(report, FIT_HEADERS))
        matches = [row for row in rows if row[1:5] == [block, 'background', '1', 'coef']]
        assert len(matches) == 1, 'The fitted table identifies the selected bank coefficient'
        start, value, _su, change = matches[0][6:]
        assert float(value) == pytest.approx(expected_value), (
            'The report uses the independently determined coefficient at the selected point'
        )
        if kind == 'resume':
            assert not start and not change, (
                'The report leaves an unknown resumed start and change blank'
            )
        else:
            assert float(start) == pytest.approx(expected_value), (
                'The authored linear observations determine the background seed for this bank'
            )
            assert not change, 'The analytical seed already equals the fitted coefficient'


def check_parallel_report(project, stage, banks, displayed, recorded):
    project.report.html_offline = False
    view = project.display.fit.results()
    expected_blocks = (
        {'other'}
        if stage == 'refit'
        else ({'experiment', 'other'} if banks == 'linked' else {'experiment'})
    )
    assert set(displayed) == expected_blocks, 'Analysis supplies every selected coefficient cell'
    for report in (BeautifulSoup(view.html, 'html.parser'), document(view)):
        rows = table_rows(named_table(report, FIT_HEADERS))
        for block, shown in displayed.items():
            matches = [row for row in rows if row[1:5] == [block, 'background', '1', 'coef']]
            assert len(matches) == 1, 'The fitted report identifies the selected bank coefficient'
            start, value, _su, change = matches[0][6:]
            offset = 4 if block == 'other' else 0
            expected_value = (6 if stage == 'first' else 8) + offset
            saved_seed = expected_value
            assert recorded[block] == pytest.approx(saved_seed), (
                f'The stored {stage} point carries its independently known {block} seed'
            )
            assert (float(value), shown['value']) == pytest.approx((
                expected_value,
                expected_value,
            )), 'The saved report and Analysis both show the independently fitted coefficient'
            displayed_start = float(shown['start']) if shown['start'] else None
            report_start = float(start) if start else None
            assert (displayed_start, report_start) == pytest.approx((
                recorded[block],
                recorded[block],
            )), f'Analysis and the report both reopen the saved seed for {stage} {block}'
            assert not change and not shown['change'], (
                'The seeded coefficient starts at the fitted value, so both leave Change blank'
            )


def check_saved_fit_report(soup, *, notebook=False):
    if notebook:
        rows = table_rows(named_table(soup, FIT_HEADERS))
        coefficient = next(
            row[7] for row in rows if row[1:5] == ['experiment', 'background', '1', 'coef']
        )
    else:
        rows = table_rows(named_table(soup, ['order', 'coefficient']))
        coefficient = next(value for order, value in rows if order == '0')
    assert float(coefficient.partition('(')[0]) == pytest.approx(6), (
        'The report keeps the fitted coefficient even after an unfitted edit'
    )
    summary = [
        [cell.get_text('', strip=True).casefold() for cell in row.find_all(['td', 'th'])]
        for row in soup.select('tr')
    ]
    assert any(row[:2] == ['dataset', 'p1.xy'] for row in summary), (
        'The statistics belong to the same selected fitted dataset'
    )
    assert any(
        len(row) >= 2 and 'reduced' in row[0] and row[1].startswith('1.7') for row in summary
    ), 'The statistics retain the saved reduced chi-square of the selected point'


@pytest.mark.parametrize('surface', ['html', 'notebook'])
def test_refused_template_point_has_status_without_fitted_values(tmp_path, surface):
    root = tmp_path / 'report-refused'
    refused_export_scan(root)
    with (root / 'analysis/results.csv').open(newline='') as stream:
        raw = next(row for row in csv.DictReader(stream) if row['file_path'] == 'scan/p2.xy')
    assert raw['start.experiment.background.1.coef'] == '73', (
        'The refused row carries a distinguishable attempted seed that the report must suppress'
    )
    project = select_scan_point(root, 'p2.xy')
    project.report.html_offline = False
    if surface == 'html':
        soup = document(project.report.as_html(offline=False, excluded=['data', 'reflections']))
    else:
        soup = document(project.display.fit.results())
    statistics = dict(
        values[:2]
        for row in soup.select('tr')
        if len(
            values := [
                cell.get_text('', strip=True).casefold() for cell in row.find_all(['td', 'th'])
            ]
        )
        == 2
    )
    assert statistics.get('dataset') == 'p2.xy', 'The report selects the readable refused point'
    assert statistics.get('dataset status') == 'failed', 'The refused attempt still reports Failed'
    fitted_count = statistics.get('files fitted', '').replace(' ', '')
    fitted_rows = []
    for table in soup.find_all('table'):
        headers = [cell.get_text(' ', strip=True).casefold() for cell in table.select('thead th')]
        if headers == FIT_HEADERS:
            fitted_rows.extend(table_rows(table))
    assert (fitted_count, len(fitted_rows)) == ('2/3', 0), (
        'The count includes only the two successful fits, and the refused point has no fitted rows'
    )


def export_point(project, destination, kind):
    destination.mkdir()
    count, failed = project._save_scan_patterns(destination)
    assert failed == [], 'The real pattern export reads the saved point rows'
    expected = (
        {'p1.csv': (20, 4)}
        if kind == 'fixed'
        else {
            'p0_experiment.csv': (79.99999984, 7),
            'p0_other.csv': (20, 4),
        }
    )
    assert count == (2 if kind == 'fixed' else 4), (
        'The exporter writes every measured bank and point'
    )
    for name, (axis, background) in expected.items():
        with (destination / name).open(newline='') as stream:
            first = next(csv.DictReader(stream))
        assert float(first['two_theta']) == pytest.approx(axis), (
            'The export uses the selected measurement axis'
        )
        assert float(first['intensity_bkg']) == pytest.approx(background, abs=1e-4), (
            'The selected pattern agrees with its independent polynomial calculation'
        )


@pytest.mark.parametrize('surface', ['html', 'notebook'])
@pytest.mark.parametrize('kind', ['fixed', 'two-banks'])
def test_report_projects_the_same_selected_scan_point(tmp_path, kind, surface):
    project = fitted_point_project(tmp_path / kind, kind)
    export_point(project, tmp_path / 'export', kind)
    if surface == 'notebook':
        project.report.html_offline = False
        soup = document(project.display.parameters.all())
        rows = table_rows(named_table(soup, HEADERS))
    else:
        soup = BeautifulSoup(
            project.report.as_html(offline=False, excluded=['data', 'reflections']),
            'html.parser',
        )
    if kind == 'fixed':
        if surface == 'notebook':
            row = next(
                r for r in rows if r[1] == 'structure' and r[2] == 'cell' and r[4] == 'length_b'
            )
            assert float(row[5]) == 6, (
                "The notebook reports the selected point's recorded fixed length"
            )
            assert not row[6], "The notebook clears the template's prior s.u. for this fixed input"
        else:
            cells = [
                [c.get_text('', strip=True) for c in row.find_all('td', recursive=False)]
                for row in soup.select('tr')
            ]
            length = next(row[1] for row in cells if len(row) == 2 and row[0] == 'b')
            assert re.fullmatch(r'6(?:\.0+)?\s*(?:Å)?', length), (
                'HTML reports the selected fixed length with no template uncertainty'
            )
    else:
        if surface == 'notebook':
            deficient = [r[5:7] for r in rows if r[1:3] == ['experiment', 'background']]
            determined = [r[5:7] for r in rows if r[1:3] == ['other', 'background']]
        else:
            banks = [
                table_rows(table)
                for table in soup.find_all('table')
                if [head.get_text('', strip=True) for head in table.select('thead th')]
                == ['order', 'coefficient']
            ]
            assert len(banks) == 2, 'The selected report contains one polynomial table per bank'
            deficient = [
                (
                    cell.split('undetermined')[0].strip(' ()'),
                    'undetermined' if 'undetermined' in cell else '',
                )
                for _, cell in banks[0]
            ]
            determined = [tuple(re.split(r'[()]', cell)[:2]) for _, cell in banks[1]]
        assert len(deficient) == len(determined) == 2, (
            'Each bank retains both analytic coefficients'
        )
        assert all(error.casefold() == 'undetermined' for _, error in deficient), (
            'The selected first bank identifies both dropped-direction uncertainties'
        )
        assert sum(float(value) for value, _ in deficient) == pytest.approx(7, abs=2e-4), (
            'The deficient bank preserves the identifiable sum even though its split is not unique'
        )
        assert [float(row[0]) for row in determined] == pytest.approx([5, 2]), (
            'The independent bank keeps its determined fit at the same selected point'
        )
        assert all(len(row) == 2 and float(row[1]) > 0 for row in determined), (
            'The other bank keeps finite positive standard uncertainties'
        )

        if surface == 'notebook':
            root = terminal_history(tmp_path / 'rank-readback', 'no_accepted_step', 'linked')
            banks = root / 'analysis/results_experiments.csv'
            with banks.open(newline='') as stream:
                stored = list(csv.DictReader(stream))
            for row in stored:
                if row['point'] == 'p0' and row['experiment'] == 'experiment':
                    row['background.2.coef.uncertainty'] = 'nan'
            with banks.open('w', newline='') as stream:
                writer = csv.DictWriter(stream, fieldnames=stored[0])
                writer.writeheader()
                writer.writerows(stored)
            check_held_slope_keeps_earlier_fit(select_scan_point(root, 'p0_a.xy'), joint=True)


def check_held_slope_keeps_earlier_fit(project, *, joint):
    coefficient = project.experiments['experiment'].background_terms[1].coef
    coefficient.free = False
    assert not coefficient.free, 'The template now holds the slope without rerunning the scan'
    notebook = document(project.display.fit.results())
    text = notebook.get_text(' ', strip=True)
    file = 'p0' if joint else 'first.xy'
    assert file in text, 'The result still identifies the earlier measured point'
    rows = table_rows(named_table(notebook, FIT_HEADERS))
    fitted = {row[3]: row for row in rows if row[1:3] == ['experiment', 'background']}
    assert fitted.keys() >= {'1', '2'}, (
        'Both earlier fitted coefficients remain in the fitted table'
    )
    assert fitted['2'][8].casefold() == 'undetermined', (
        'The earlier fitted slope still has undefined uncertainty after it is held'
    )
    assert sum(float(fitted[key][7]) for key in ('1', '2')) == pytest.approx(7, abs=2e-4), (
        'The earlier coefficients retain their analytically identifiable sum'
    )


def fit_other_file(root):
    source = rowless_other_file(root)
    fitted = edi.Project.load(source)
    result = fitted.analysis.fit()
    assert result._rank_deficiency == 1 and len(result._undetermined_columns) == 2, (
        'The separately measured near-collinear file supplies one null direction and two names'
    )
    fitted.analysis.fitting_mode = 'sequential'
    fitted.analysis.template_file = 'p0.xy'
    return source, fitted


def check_report_omits_foreign_rank(fitted):
    soup = document(fitted.report.as_html(offline=False, excluded=['data', 'reflections']))
    rows = table_rows(named_table(soup, ['order', 'coefficient']))
    assert [row[0] for row in rows] == ['0', '1'], (
        'The report still presents both polynomial coefficients'
    )
    assert all('undetermined' not in row[1].casefold() for row in rows), (
        'The standalone covariance for another file cannot mark the start file in the report'
    )


def test_rowless_report_does_not_assign_the_other_files_rank_warning(tmp_path):
    source, fitted = fit_other_file(tmp_path / 'rowless-other-file')
    assert not (source / 'analysis/results.csv').exists(), (
        'No scan row establishes any fitted uncertainty for the selected start file'
    )
    check_report_omits_foreign_rank(fitted)

    root = authored_single_rank_record(tmp_path / 'historical-rank', historical=True)
    reopened = edi.Project.load(root)
    report = document(reopened.report.as_html(offline=False, excluded=['data', 'reflections']))
    text = report.get_text(' ', strip=True)
    assert 'p0.xy' in text, 'The historical fit report names the other dataset'
    assert 'not checked' in text, 'The historical fit values are explicitly qualified'
    check_report_omits_foreign_rank(reopened)


@pytest.mark.parametrize('refusal', ['measured-file', 'results-table'])
def test_refused_scan_report_does_not_assign_the_other_files_rank_warning(tmp_path, refusal):
    source, fitted = fit_other_file(tmp_path / 'rowless-other-file')
    if refusal == 'measured-file':
        (source / 'scan/p0.xy').write_text('no usable diffraction measurements\n')
    else:
        (source / 'analysis/results.csv').write_text('bad_scan_header\n')
        with pytest.raises(ValueError, match=r'analysis/results\.csv'):
            fitted._scan_notes()
    check_report_omits_foreign_rank(fitted)


def test_report_derives_fcj_change_from_the_positive_saved_start(tmp_path):
    source = scan_history(tmp_path / 'fcj-start', mode='sequential')
    bank = source / 'experiments/experiment.edi'
    profile = '_peak.type cwl-tch-pseudo-voigt'
    text = bank.read_text()
    assert profile + '\n' in text
    bank.write_text(
        text.replace(
            profile + '\n',
            profile + '-fcj\n_instrument_profile.asym_fcj_sl -0.021()\n'
            '_instrument_profile.asym_fcj_dl 0.073\n',
        )
    )
    column = 'experiment.instrument_profile.asym_fcj_sl'
    with (source / 'analysis/results.csv').open('w', newline='') as stream:
        writer = csv.writer(stream)
        writer.writerow([
            'file_path',
            'fit_result.reduced_chi_square',
            'fit_result.success',
            'fit_result.iterations',
            column,
            f'{column}.uncertainty',
            f'start.{column}',
        ])
        writer.writerow(['scan/p0.xy', 1.7, 'True', 1, 0.028, 0.001, 0.021])
    project = edi.Project.load(source)
    project.report.html_offline = False
    notebook = project.display.fit.results()
    for report in (BeautifulSoup(notebook.html, 'html.parser'), document(notebook)):
        rows = table_rows(named_table(report, FIT_HEADERS))
        [aperture] = [row for row in rows if row[1:3] == ['experiment', 'instrument_profile']]
        start, value, su, change = aperture[6:]
        assert [float(start), float(value), float(su)] == pytest.approx([0.021, 0.028, 0.001])
        assert float(change.removesuffix('↑').strip().removesuffix('%')) == pytest.approx(
            100 * (0.028 - 0.021) / 0.021, abs=0.05
        ), 'Change uses the saved positive aperture rather than the negative instrument value'


def test_python_scan_report_runs_initially_due_estimate(tmp_path):
    fixture = (
        Path(__file__).resolve().parents[2]
        / 'fixtures/background_estimate/projects/fitted-auto-polynomial'
    )
    source = tmp_path / 'scan-report-due'
    shutil.copytree(fixture, source)
    bank = source / 'experiments/d20.edi'
    text = bank.read_text()
    assert '_background_estimate.max_terms 3\n' in text, (
        'The held estimate starts with the authored three-term setting'
    )
    bank.write_text(
        text.replace('_background_estimate.max_terms 3\n', '_background_estimate.max_terms 1\n')
    )
    analysis = source / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('_fitting_mode.type single', '_fitting_mode.type sequential')
        + '\n_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.xy\n'
    )
    (source / 'scan').mkdir()
    (source / 'scan/p0.xy').write_text('20 10 1\n30 12 1\n')
    (source / 'analysis/results.csv').write_text('bad_scan_header\n')
    control = edi.Project.load(source)
    check = edi.Project.load(source)

    def coefficients(project):
        return [term.coef.value for term in project.experiment.background_terms]

    assert len(coefficients(check)) == 3, 'Loading leaves the authored old estimate intact'
    control.analysis.calculate()
    expected = coefficients(control)
    assert len(expected) == 1, 'The independently calculated control applies the one-term setting'
    with pytest.raises(ValueError, match=r'analysis/results\.csv'):
        check._scan_notes()
    before = {path: path.read_bytes() for path in source.rglob('*') if path.is_file()}
    html = BeautifulSoup(
        check.report.as_html(offline=False, excluded=['data', 'reflections']), 'html.parser'
    )
    rows = json.loads(html.select_one('script#edi-report-model').string)['parameters']
    reported = [row for row in rows if row['unique_name'].startswith('d20.background.')]
    assert coefficients(check) == expected, 'The Python report applies the initial due estimate'
    assert [row['value'] for row in reported] == expected, (
        'The refused row report carries the same estimate as the calculated control'
    )
    assert all(not row.get('start_cell') and not row.get('su_rank') for row in reported), (
        'The estimate does not supply a fitted Start or a rank mark'
    )
    assert {path: path.read_bytes() for path in source.rglob('*') if path.is_file()} == before, (
        'Rendering a report leaves all saved project files intact'
    )


def scan_scale_rows(project):
    project.report.html_offline = False
    report = BeautifulSoup(project.display.fit.results().html, 'html.parser')
    return {
        row[1]: row[6:]
        for row in table_rows(named_table(report, FIT_HEADERS))
        if row[2:5] == ['linked_structure', 'phase', 'scale']
    }


def test_zero_su_without_recorded_starts_reads_undetermined(tmp_path):
    scales = scan_scale_rows(undetermined_without_starts(tmp_path / 'undo-scan'))
    assert set(scales) == {'zeta', 'alpha'}, 'An older row is read by the present free flags'
    for bank, expected in (('zeta', 2.6), ('alpha', 4.2)):
        start, value, su, change = scales[bank]
        assert float(value) == pytest.approx(expected, rel=0.005), f'{bank} keeps its fitted scale'
        assert su.casefold() == 'undetermined', f'{bank} shows its fitted zero s.u.'
        assert not start and not change, f'{bank} leaves its unknown Start and Change blank'


def test_scale_freed_after_the_fit_is_not_undetermined(tmp_path):
    scales = scan_scale_rows(scale_freed_after_fit(tmp_path / 'held-scale'))
    start, value, su, _change = scales['zeta']
    assert float(value) > 0 and float(start) == pytest.approx(2.0, rel=0.005), (
        'The fitted bank keeps its value and recorded Start'
    )
    assert su.casefold() != 'undetermined', 'The fitted bank keeps its s.u.'
    assert 'undetermined' not in ' '.join(scales.get('alpha', [])).casefold(), (
        'A scale held in the stored fit has no undetermined s.u. after it is freed'
    )
