# SPDX-License-Identifier: BSD-3-Clause
"""Size and strain coefficients show their numbers and units the same way wherever they appear."""

from __future__ import annotations

import json
import math
import shutil
from collections.abc import Callable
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


ALIASES = (
    '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
    's040 pattern.microstructure_strain_coefficient.LaMnO3.S040.value\n'
    's004 pattern.microstructure_strain_coefficient.LaMnO3.S004.value\n'
    'scale pattern.linked_structure.LaMnO3.scale\n'
    'occ LaMnO3.atom_site.La.occupancy\n'
)


def with_constraint(folder: Path, constraint: str) -> Path:
    """Write the project with a constraint in an analysis file of before the plain units."""
    shutil.copytree(PROJECT, folder)
    with (folder / 'analysis/analysis.edi').open('a', encoding='utf-8') as analysis:
        analysis.write(
            f'{ALIASES}\nloop_\n_constraint.id\n_constraint.expression\nc1 "{constraint}"\n'
        )
    return folder


def with_name(folder: Path, spelled: str | None) -> Path:
    """Write the record's name as `spelled`, or leave its tag out."""
    record = folder / 'project.edi'
    lines = record.read_text('utf-8').splitlines(keepends=True)
    at = next(i for i, line in enumerate(lines) if line.startswith('_metadata.name'))
    lines[at : at + 1] = [] if spelled is None else [f'_metadata.name {spelled}\n']
    record.write_text(''.join(lines), 'utf-8')
    return folder


def opened_as(kind: str, folder: Path) -> tuple[Path, str]:
    """Return what the user opens and the name a message gives the project."""
    if kind == 'named':
        return folder, 'pd-neut-cwl_lamn-3t2'
    if kind == 'named as a new project':
        return with_name(folder, 'untitled_project'), 'untitled_project'
    with_name(folder, '?' if kind.startswith('empty') else None)
    if kind.endswith('archive'):
        packed = shutil.make_archive(str(folder.parent / 'sent'), 'zip', folder)
        return Path(packed), 'sent.zip'
    return (folder / 'project.edi' if kind.endswith('record') else folder), folder.name


@pytest.mark.parametrize(
    'kind',
    [
        'named',
        'named as a new project',
        'folder',
        'record',
        'archive',
        'empty folder',
        'empty record',
        'empty archive',
    ],
)
def test_a_changed_constraint_is_told_with_the_name_the_user_knows(
    kind: str, tmp_path: Path, capfd: pytest.CaptureFixture[str]
) -> None:
    folder = with_constraint(tmp_path / 'lamno3', 's004 = s040/10 + 20')
    place, name = opened_as(kind, folder)
    edi.Project.load(str(place))
    told = capfd.readouterr().err
    assert (
        "The units of size and strain changed, so the constraint 's004 = s040/10 + 20' "
        f"of the project '{name}' now reads 's004 = s040/10 + 8e-11'. It means the same."
    ) in told


# Each constraint of before, as it reads in the present units, and the older number it sets.
@pytest.mark.parametrize(
    ('before', 'now', 'older'),
    [
        ('s004 = s040/10 + 20', 's004 = s040/10 + 8e-11', lambda b: b / 10 + 20),
        ('s004 = (s040/10 + 20)', 's004 = (s040/10 + 8e-11)', lambda b: b / 10 + 20),
        ('s004 = abs(s040) - 20', 's004 = abs(s040) - 8e-11', lambda b: b - 20),
        ('s004 = s040/10 + sqrt(400)', 's004 = s040/10 + 4e-12*sqrt(400)', lambda b: b / 10 + 20),
        ('s004 = 2*(s040/20 + 10)', 's004 = 2*(s040/20 + 4e-11)', lambda b: b / 10 + 20),
        (
            's004 = 20*exp(-s040/2000)',
            's004 = 4e-12 * (20 * exp(-(s040 / 4e-12) / 2000))',
            lambda b: 20 * math.exp(-b / 2000),
        ),
    ],
)
def test_a_constraint_of_before_keeps_its_form_value_and_curve(
    before: str, now: str, older: Callable[[float], float], tmp_path: Path
) -> None:
    def state(project: edi.Project) -> tuple[str, float, list[float]]:
        project.analysis.calculate()
        experiment = project.experiments['pattern']
        values = {
            row.basis_label: row.value.value
            for row in experiment.microstructure_strain_coefficients
        }
        (constraint,) = project.analysis.constraints
        return constraint.expression, values['S004'], list(experiment.data.intensity_calc)

    expected = 4e-12 * older(6.624712e-9 / 4e-12)
    project = edi.Project.load(str(with_constraint(tmp_path / 'older', before)))
    text, value, curve = state(project)
    assert text == now
    assert value == pytest.approx(expected, rel=1e-13)
    project.save_as(str(tmp_path / 'saved'))
    text, value, again = state(edi.Project.load(str(tmp_path / 'saved')))
    assert text == now
    assert value == pytest.approx(expected, rel=1e-13)
    assert again == pytest.approx(curve, rel=1e-3, nan_ok=True)


def test_python_shows_every_digit_that_a_save_keeps(tmp_path: Path) -> None:
    # The occupancy follows from S040 and is no number once S040 is rounded by its s.u.,
    # so the pattern would not calculate: the save then keeps the digits that it needs.
    folder = with_constraint(tmp_path / 'project', 'occ = sqrt((s040 - 1655.5)/100)')
    project = edi.Project.load(str(folder))
    experiment = project.experiments['pattern']
    (s040,) = [
        row.value
        for row in experiment.microstructure_strain_coefficients
        if row.basis_label == 'S040'
    ]
    s040.value, s040.uncertainty, s040.free = 6.624e-9, 8.37e-10, True
    project.save_as(str(tmp_path / 'saved'))
    text = (tmp_path / 'saved/experiments/pattern.edi').read_text('utf-8')
    (line,) = [line for line in text.splitlines() if line.startswith('LaMnO3 S040 ')]
    written = line.split()[2]
    assert written.startswith('6.624e-9(')
    shown = f'<value = {written} Å⁻⁴ (free=True)>'
    assert repr(s040) == shown
    opened = edi.Project.load(str(tmp_path / 'saved'))
    (again,) = [
        row.value
        for row in opened.experiments['pattern'].microstructure_strain_coefficients
        if row.basis_label == 'S040'
    ]
    assert repr(again) == shown
    # A calculation gives the occupancy its value again and changes no number of the files.
    opened.calculate()
    assert repr(again) == shown
