# SPDX-License-Identifier: BSD-3-Clause
"""Size and strain coefficients show their numbers and units the same way wherever they appear."""

from __future__ import annotations

import json
import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).parents[1]
PROJECT = ROOT / 'docs/user/cli/pd-neut-cwl_lamn-3t2/project'
SCAN = ROOT / 'tests/fixtures/report_evolution/project'
COEFFICIENT = 'microstructure_strain_coefficient.phase.S040.value'


def test_python_shows_a_coefficient_with_its_power_of_ten_and_unit(tmp_path: Path) -> None:
    shutil.copytree(PROJECT, tmp_path / 'project')
    project = edi.Project.load(str(tmp_path / 'project'))
    coefficients = {
        row.basis_label: row.value
        for row in project.experiments['pattern'].microstructure_strain_coefficients
    }
    s040 = coefficients['S040']
    s040.value, s040.uncertainty = 6.518e-9, 8.37e-10
    assert repr(s040) == '<value = 6.52e-9(84) Å⁻⁴ (free=True)>'
    assert (s040.units, coefficients['S004'].units) == ('Å⁻⁴', 'Å⁻⁴')
    assert repr(coefficients['S004']) == '<value = 0 Å⁻⁴ (free=False)>'


def test_a_fit_table_names_the_unit_without_its_project(tmp_path: Path) -> None:
    shutil.copytree(PROJECT, tmp_path / 'project')
    project = edi.Project.load(str(tmp_path / 'project'))
    outcome = project.analysis.fit()
    (line,) = [row for row in edi.parameter_table(outcome).splitlines() if 'S040' in row]
    assert 'Å⁻⁴' in line


def test_a_report_keeps_the_unit_of_a_coefficient_its_model_no_longer_has(tmp_path: Path) -> None:
    shutil.copytree(SCAN, tmp_path / 'project')
    results = tmp_path / 'project/analysis/results.csv'
    header, *rows = results.read_text('utf-8').splitlines()
    column = f'bank.{COEFFICIENT}'
    lines = [f'{header},{column},{column}.uncertainty', *(f'{row},1630,210' for row in rows)]
    results.write_text('\n'.join(lines) + '\n', 'utf-8')
    project = edi.Project.load(str(tmp_path / 'project'))
    model = json.loads(project.report.model().to_json())
    (series,) = [item for item in model['evolution'] if item['name'] == column]
    assert series['units'] == 'Å⁻⁴'
    # The file is of before: its numbers become the present ones.
    assert series['points'][0]['y'] == pytest.approx(6.52e-9, rel=1e-12)


def test_an_analysis_file_of_a_newer_version_is_refused(tmp_path: Path) -> None:
    shutil.copytree(SCAN, tmp_path / 'project')
    analysis = tmp_path / 'project/analysis/analysis.edi'
    text = analysis.read_text('utf-8')
    analysis.write_text(
        text.replace('_edi.schema_version 3', '_edi.schema_version 99', 1), 'utf-8'
    )
    with pytest.raises(Exception, match=r'analysis\.edi.*newer version of edi.*99'):
        edi.Project.load(str(tmp_path / 'project'))


def test_a_constraint_of_before_is_told_in_the_form_its_author_wrote(
    tmp_path: Path, capfd: pytest.CaptureFixture[str]
) -> None:
    shutil.copytree(PROJECT, tmp_path / 'lamno3')
    # An analysis file without the mark of the present units: its numbers are of before.
    with (tmp_path / 'lamno3/analysis/analysis.edi').open('a', encoding='utf-8') as analysis:
        analysis.write(
            '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
            's040 pattern.microstructure_strain_coefficient.LaMnO3.S040.value\n'
            's004 pattern.microstructure_strain_coefficient.LaMnO3.S004.value\n'
            '\nloop_\n_constraint.id\n_constraint.expression\ns004 "s004 = s040/10 + 20"\n'
        )
    project = edi.Project.load(str(tmp_path / 'lamno3'))
    told = capfd.readouterr().err
    assert "The units of size and strain changed, so the constraint 's004 = s040/10 + 20'" in told
    assert "of the project 'lamno3' now reads 's004 = s040/10 + 8e-11'." in told
    assert str(tmp_path) not in told
    project.save_as(str(tmp_path / 'saved'))
    saved = (tmp_path / 'saved/analysis/analysis.edi').read_text('utf-8')
    assert 's004 = s040/10 + 8e-11' in saved
