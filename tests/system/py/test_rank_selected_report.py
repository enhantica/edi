"""Rendered scan reports follow the selected point and its saved measurements."""

import csv
import re

import pytest
from bs4 import BeautifulSoup

from tests.fixtures.rank_deficiency.selected_points import fitted_point_project
from tests.integration.py.test_parameter_table_notation import HEADERS
from tests.system.py.test_tutorial_display_tables import document, named_table


def table_rows(table):
    return [
        [cell.get_text('', strip=True) for cell in row.find_all('td', recursive=False)]
        for row in table.select('tbody tr')
    ]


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
                [c.get_text(' ', strip=True) for c in row.find_all('td', recursive=False)]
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
