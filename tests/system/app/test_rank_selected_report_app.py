"""The application projects the same recorded inputs used by the report gate."""

import csv

import pytest
from bs4 import BeautifulSoup

from tests.fixtures.rank_deficiency.selected_points import (
    fitted_point_project,
    fitted_start_scan,
    refused_export_scan,
)
from tests.system.app.test_release_application_behavior import run_release_case
from tests.system.py.test_rank_selected_report import (
    check_report_start_and_change,
    check_saved_fit_report,
)
from tests.system.py.test_tutorial_display_tables import document


@pytest.mark.parametrize('kind', ['fixed', 'two-banks'])
def test_app_reads_the_selected_report_point(tmp_path, kind):
    fitted_point_project(tmp_path / kind, kind)
    suffix = kind.replace('-', '_')
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_point_projection_{suffix}'
    )


@pytest.mark.parametrize('kind', ['prior', 'bank', 'resume'])
def test_report_and_analysis_agree_on_selected_point_start(tmp_path, kind):
    project = fitted_start_scan(tmp_path / f'start-{kind}', kind)
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_point_start_{kind}')
    check_report_start_and_change(project, kind)


def test_all_datasets_and_report_use_saved_fit_after_editing_start(tmp_path):
    root = tmp_path / 'export'
    project = fitted_start_scan(root, 'prior')
    destination = tmp_path / 'all-patterns'
    destination.mkdir()
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', 'test_export_saved_fit')
    patterns = next(destination.glob('*-patterns'))
    assert background_at_origin(patterns / 'p1.csv') == pytest.approx(6), (
        'All datasets uses the saved fit for the edited point'
    )
    saved = next((root / 'reports').glob('*.html'))
    check_saved_fit_report(BeautifulSoup(saved.read_text(), 'html.parser'))
    project.report.html_offline = False
    check_saved_fit_report(document(project.display.fit.results()), notebook=True)


def background_at_origin(path):
    with path.open(newline='') as stream:
        row = next(row for row in csv.DictReader(stream) if float(row['two_theta']) == 40)
    return float(row['intensity_bkg'])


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
