"""The application projects the same recorded inputs used by the report gate."""

import csv
import json
import shutil
from pathlib import Path

import edi
import pytest
from bs4 import BeautifulSoup

from tests.fixtures.loop_parameter_ids.historical_bytes import historical_fit_membership
from tests.fixtures.rank_deficiency.lifecycles import materialize
from tests.fixtures.rank_deficiency.selected_points import (
    authored_single_rank_record,
    fitted_parallel_scan,
    fitted_point_project,
    fitted_start_scan,
    legacy_continue_scan,
    legacy_results,
    linked_refusal,
    prepared_width_scan,
    refused_export_scan,
    select_scan_point,
    undo_scan,
)
from tests.system.app.test_release_application_behavior import run_release_case
from tests.system.py.test_rank_selected_report import (
    FIT_HEADERS,
    check_parallel_report,
    check_report_omits_foreign_rank,
    check_report_start_and_change,
    check_saved_fit_report,
    table_rows,
)
from tests.system.py.test_tutorial_display_tables import document, named_table


@pytest.mark.parametrize('kind', ['fixed', 'two-banks'])
def test_app_reads_the_selected_report_point(tmp_path, kind):
    fitted_point_project(tmp_path / kind, kind)
    suffix = kind.replace('-', '_')
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_point_projection_{suffix}'
    )

    if kind == 'fixed':
        check_relink_clears_rank_marks(tmp_path)


def check_relink_clears_rank_marks(tmp_path):
    source = authored_single_rank_record(tmp_path / 'rowless-other-file')
    path = source / 'analysis/analysis.edi'
    membership = frozenset({'experiment.background.1', 'experiment.background.2'})
    historical_fit_membership(path.read_bytes(), fitted_ids=membership)
    replacement = tmp_path / 'replacement-rank-data'
    shutil.copytree(source / 'scan', replacement)
    with (replacement / 'p0.xy').open('a') as stream:
        stream.write('95 6 1\n')

    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', 'test_relink_rank_fit')
    assert b'_fit_result.scope' not in path.read_bytes(), (
        'Save does not retain the old fit outcome'
    )
    historical_fit_membership(path.read_bytes(), fitted_ids=frozenset())
    check_report_omits_foreign_rank(edi.Project.load(source))


@pytest.mark.parametrize('kind', ['prior', 'bank', 'resume'])
def test_report_and_analysis_agree_on_selected_point_start(tmp_path, kind):
    root = tmp_path / f'start-{kind}'
    project = fitted_start_scan(root, kind)
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_point_start_{kind}')
    bank = 'other' if kind == 'bank' else 'experiment'
    point = 'p0' if kind == 'resume' else 'p1'
    expected_seed = {'prior': 6, 'bank': 7, 'resume': None}[kind]
    if expected_seed is None:
        assert saved_seed(root, point, bank) is None, 'The legacy row has no seed'
    else:
        assert saved_seed(root, point, bank) == pytest.approx(expected_seed), (
            'The selected bank saves the seed determined by its own linear observations'
        )
    check_report_start_and_change(project, kind)


def test_all_datasets_and_report_use_saved_fit_after_editing_start(tmp_path):
    root = tmp_path / 'export'
    fitted_start_scan(root, 'prior')
    destination = tmp_path / 'all-patterns'
    destination.mkdir()
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', 'test_export_saved_fit')
    patterns = next(destination.glob('*-patterns'))
    assert background_at_origin(patterns / 'p1.csv') == pytest.approx(6), (
        'All datasets uses the saved fit for the edited point'
    )
    saved = next((root / 'reports').glob('*.html'))
    check_saved_fit_report(BeautifulSoup(saved.read_text(), 'html.parser'))
    project = edi.Project.load(root)
    project.report.html_offline = False
    check_saved_fit_report(document(project.display.fit.results()), notebook=True)


def background_at_origin(path):
    with path.open(newline='') as stream:
        row = next(row for row in csv.DictReader(stream) if float(row['two_theta']) == 40)
    return float(row['intensity_bkg'])


def saved_seed(root, point, bank):
    with (root / 'analysis/results.csv').open(newline='') as stream:
        rows = csv.DictReader(stream)
        key = 'point' if 'point' in rows.fieldnames else 'file_path'
        row = next(row for row in rows if Path(row[key]).stem == point)
    value = row.get(f'start.{bank}.background.1.coef', '')
    return float(value) if value else None


def test_bulk_export_uses_template_for_a_readable_refused_point(tmp_path):
    project = refused_export_scan(tmp_path / 'export-refused')
    destination = tmp_path / 'patterns'
    destination.mkdir()
    count, failed = project._save_scan_patterns(destination)
    assert (count, failed) == (3, []), 'A readable refused observation still exports a pattern'
    assert background_at_origin(destination / 'p1.csv') == pytest.approx(6), (
        'The successful point uses its saved fitted template-independent coefficient'
    )
    assert background_at_origin(destination / 'p2.csv') == pytest.approx(4), (
        'The refused point uses the authored template instead of its failed worker coefficient'
    )


@pytest.mark.parametrize(
    ('stage', 'banks'),
    [
        ('first', 'single'),
        ('first', 'linked'),
        ('later', 'single'),
        ('later', 'linked'),
        ('own', 'linked'),
        ('refit', 'linked'),
    ],
)
def test_parallel_scan_only_shows_starts_supported_by_the_saved_fit(tmp_path, stage, banks):
    root = tmp_path / f'parallel-{stage}-{banks}'
    fitted_parallel_scan(root, stage, banks)
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_parallel_start_{stage}_{banks}'
    )
    displayed = json.loads((root / 'shown-starts.json').read_text())
    index = 1 if stage == 'first' else 3
    file = f'p{index}{"_a" if banks == "linked" else ""}.xy'
    project = select_scan_point(root, file)
    recorded = {bank: saved_seed(root, f'p{index}', bank) for bank in displayed}
    check_parallel_report(project, stage, banks, displayed, recorded)


def test_legacy_fitted_scan_zero_su_is_distinct_from_unfitted_and_edited(tmp_path):
    root = materialize(tmp_path / 'scan-zero', 'scan-zero')
    legacy_results(root, [('first.xy', 4, 0)])
    materialize(tmp_path / 'unfitted', 'scan-zero')
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', 'test_zero_scan_result')
    shown = json.loads((root / 'shown-zero.json').read_text())
    project = edi.Project.load(root)
    project.report.html_offline = False
    rows = table_rows(named_table(document(project.display.fit.results()), FIT_HEADERS))
    coefficient = next(
        row for row in rows if row[1:5] == ['experiment', 'background', '1', 'coef']
    )
    expected = ['', 'undetermined', '']
    assert (shown, [coefficient[6], coefficient[8].casefold(), coefficient[9]]) == (
        expected,
        expected,
    ), 'Analysis and the report label the fitted zero s.u. with unknown Start and Change'


def test_refused_linked_point_keeps_template_banks_and_intensities_in_analysis(tmp_path):
    linked_refusal(tmp_path / 'refused', saved=True)
    linked_refusal(tmp_path / 'template', saved=False)
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', 'test_refused_linked_analysis')
    patterns = []
    for kind in ('refused', 'template'):
        with (tmp_path / f'{kind}.csv').open(newline='') as stream:
            patterns.append(list(csv.DictReader(stream)))
    assert any(float(row['intensity_calc_nuclear[structure]']) > 0 for row in patterns[1]), (
        'The template pattern exercises the authored Pawley reflection'
    )
    assert patterns[0] == patterns[1], (
        'The refused point draws the template despite stale bank and intensity records'
    )


@pytest.mark.parametrize('banks', ['single', 'linked'])
def test_continue_adopts_rows_after_a_legacy_header_widens(tmp_path, banks):
    root = tmp_path / f'continue-{banks}'
    keys = legacy_continue_scan(root, banks)
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_continue_legacy_{banks}'
    )
    with (root / 'analysis/results.csv').open(newline='') as stream:
        reader = csv.DictReader(stream)
        seeds = [name for name in reader.fieldnames if name.startswith('start.')]
        rows = list(reader)
    assert seeds, 'Continue widens the legacy results with the saved seeds'
    if banks == 'linked':
        names = [row['point'] for row in rows]
    else:
        names = [Path(row['file_path']).stem for row in rows]
    assert names == list(keys), 'Continue keeps the retained point and writes every new point once'
    assert all(not rows[0][name] for name in seeds), 'The retained legacy point has unknown seeds'
    assert all(row[name] for row in rows[1:] for name in seeds), (
        'Each newly adopted fit has a seed for every fitted slot'
    )


def test_scan_edit_history_preserves_fitted_cells_until_reset(tmp_path):
    root = tmp_path / 'undo-scan'
    undo_scan(root)
    result_files = [
        root / 'analysis' / name for name in ('results.csv', 'results_experiments.csv')
    ]
    project = edi.Project.load(root)
    project.report.html_offline = False
    view = project.display.fit.results()
    report = table_rows(named_table(BeautifulSoup(view.html, 'html.parser'), FIT_HEADERS))
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', 'test_reset_and_scan_edit_history'
    )
    cells = json.loads((root / 'undo-cells.json').read_text())
    assert all(not path.exists() for path in result_files), (
        'Reset and the following Undo leave both result files removed'
    )
    targets = {
        'shared': (['phase', 'cell', '', 'length_a'], 4.1, 4.16, 4.1),
        'bank': (['zeta', 'linked_structure', 'phase', 'scale'], 2.0, 2.6, 2.0),
        'seedless': (['alpha', 'linked_structure', 'phase', 'scale'], None, 4.2, 5.0),
    }
    for key, (identity, expected_start, expected_value, template_value) in targets.items():
        for state in ('reset', 'afterResetUndo'):
            cleared = cells[state][key]
            assert cleared['value'] == pytest.approx(template_value), (
                f'{state} shows the template value for {key}'
            )
            assert cleared['free'], f'{state} keeps the template Free flag for {key}'
            assert not any((
                cleared['start'],
                cleared['change'],
                cleared['undefinedSu'],
                cleared['advice'],
            )), f'{state} clears Start, Change and the undetermined mark for {key}'
        restored = cells['undone'][key]
        assert restored['undefinedSu'] and not restored['advice'], (
            f'Undo restores the fitted zero s.u. independently of rank advice for {key}'
        )
        assert restored == cells['before'][key] == cells['redone'][key], (
            f'Undo and Redo rebuild all the original {key} Analysis cells'
        )
        row = next(row for row in report if row[1:5] == identity)
        start, value, su, change = row[6:]
        assert su.casefold() == 'undetermined', (
            'The saved-fit HTML shows the same fitted zero s.u.'
        )
        assert (restored['value'], float(value)) == pytest.approx(
            (expected_value, expected_value), rel=0.005
        ), f'Analysis and HTML restore the authored {key} value'
        if expected_start is None:
            assert not any((start, change, restored['start'], restored['change'])), (
                'The restored fitted bank slot preserves its unknown Start and Change'
            )
            continue
        assert (float(restored['start']), float(start)) == pytest.approx((
            expected_start,
            expected_start,
        )), f'Analysis and HTML restore the saved {key} Start'
        percent = (expected_value - expected_start) / expected_start * 100
        assert (
            float(restored['change'].rstrip('% ')),
            float(change.rstrip('↑% ')),
        ) == pytest.approx((percent, percent), abs=0.15), (
            f'Analysis and HTML restore the {key} Change from its seed'
        )


def test_analysis_and_report_use_the_admitted_gaussian_width_start(tmp_path):
    root = tmp_path / 'prepared-width'
    prepared_width_scan(root)
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', 'test_prepared_width_seed')
    shown = json.loads((root / 'width-cells.json').read_text())
    with (root / 'analysis/results.csv').open(newline='') as stream:
        row = next(row for row in csv.DictReader(stream) if row['point'] == 'p1')
    recorded = row.get('start.zeta.instrument_profile.broad_gauss_w', '')
    assert recorded, 'The terminal result saves the edited bank width seed'
    seed = float(recorded)
    assert seed == pytest.approx(0.1), (
        'The seed is the width admitted by the solver after the edit'
    )
    project = edi.Project.load(root)
    project.report.html_offline = False
    view = project.display.fit.results()
    report = table_rows(named_table(BeautifulSoup(view.html, 'html.parser'), FIT_HEADERS))
    row = next(row for row in report if row[1] == 'zeta' and row[4] == 'broad_gauss_w')
    start, value, _su, change = row[6:]
    assert (shown['value'], float(value)) == pytest.approx((0.15, 0.15), abs=0.002), (
        'Analysis and HTML recover the Gaussian width of the frozen profile'
    )
    assert (float(shown['start']), float(start)) == pytest.approx((seed, seed)), (
        'Analysis and HTML read the saved positive width seed'
    )
    assert (float(shown['change'].rstrip('% ')), float(change.rstrip('↑% '))) == pytest.approx(
        (50, 50), abs=0.3
    ), 'The displayed width Change comes from the admitted 0.1 seed'
