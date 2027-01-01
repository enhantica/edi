# SPDX-License-Identifier: BSD-3-Clause
"""Size and strain coefficients show their numbers and units the same way wherever they appear."""

from __future__ import annotations

import csv
import json
import math
import re
import shutil
from collections.abc import Callable
from decimal import ROUND_CEILING, Decimal
from pathlib import Path

import edi
import gemmi
import pytest

from tools.testing.project_fixtures import fixture_project

ROOT = Path(__file__).parents[1]
# The frozen input also supplies the desktop's old-unit Save regression.
PROJECT = fixture_project('pd-neut-cwl_lamn-3t2')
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


def old_units_fit_project(folder: Path, mode: str) -> dict[str, str]:
    shutil.copytree(PROJECT, folder)
    bank = folder / 'experiments/pattern.edi'
    text = bank.read_text('utf-8')
    text, count = re.subn(
        r'^LaMnO3 S040 .*$', 'LaMnO3 S040 1656.1781234()', text, flags=re.MULTILINE
    )
    assert count == 1
    text, count = re.subn(
        r'^_edi.schema_version [68]$', '_edi.schema_version 6', text, flags=re.MULTILINE
    )
    assert count == 1
    bank.write_text(text, 'utf-8')
    phases = {'pattern': 'LaMnO3'}
    if mode != 'single':
        other = text.replace('data_pattern\n', 'data_second\n', 1)
        if mode == 'independent':
            structure = folder / 'structures/LaMnO3.edi'
            structure.with_name('SecondPhase.edi').write_text(
                structure.read_text('utf-8').replace('LaMnO3', 'SecondPhase'), 'utf-8'
            )
            other = other.replace('LaMnO3', 'SecondPhase')
            phases['second'] = 'SecondPhase'
        else:
            phases['second'] = 'LaMnO3'
        bank.with_name('second.edi').write_text(other, 'utf-8')
    analysis = folder / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text('utf-8').replace(
            '_fitting_mode.type single', f'_fitting_mode.type {mode}'
        ),
        'utf-8',
    )
    return phases


def project_file_bytes(folder: Path) -> dict[Path, bytes]:
    return {
        path.relative_to(folder): path.read_bytes() for path in folder.rglob('*') if path.is_file()
    }


def check_fit_bank_units(path: Path, project: edi.Project, phases: dict[str, str]) -> None:
    with path.open(newline='', encoding='utf-8') as stream:
        rows = list(csv.DictReader(stream))
    assert sorted(row['experiment'] for row in rows) == sorted(phases)
    for row in rows:
        bank = row['experiment']
        assert row['file_path'] == f'experiments/{bank}.edi'
        assert list(row)[-1] == '_edi.schema_version' and row['_edi.schema_version'] == '8'
        column = COEFFICIENT.replace('.phase.', f'.{phases[bank]}.')
        coefficient = next(
            item.value
            for item in project.experiments[bank].microstructure_strain_coefficients
            if item.basis_label == 'S040'
        )
        value = row[column]
        assert 'e-' in value and 0 < float(value) < 1e-4, 'The values are in physical units'
        # IUCr 1999 rounds the s.u. upward to two significant digits after noise at
        # the eighth digit is removed. The value is rounded at its own last place.
        uncertainty = Decimal(f'{coefficient.uncertainty or 0:.8g}')
        if uncertainty:
            place = Decimal(1).scaleb(uncertainty.adjusted() - 1)
            uncertainty = uncertainty.quantize(place, rounding=ROUND_CEILING)
        assert Decimal(row[f'{column}.uncertainty']) == uncertainty
        half_digit = float(Decimal(5).scaleb(Decimal(value).as_tuple().exponent - 1))
        assert float(value) == pytest.approx(coefficient.value, abs=half_digit, rel=0)


@pytest.mark.parametrize('mode', ['single', 'joint', 'independent'])
def test_ordinary_fit_leaves_old_units_on_disk_until_save(tmp_path: Path, mode: str) -> None:
    folder = tmp_path / 'project'
    phases = old_units_fit_project(folder, mode)
    before = project_file_bytes(folder)
    project = edi.Project.load(folder)
    assert project.analysis.fitting_mode == mode
    fit = project.analysis.fit()
    assert fit.converged and fit.iterations > 0
    after = project_file_bytes(folder)
    results, banks = Path('analysis/results.csv'), Path('analysis/results_experiments.csv')
    assert set(after) - set(before) == {results, banks}, 'The fit writes only its two tables'
    assert {name: after[name] for name in before} == before, (
        'Every original file is byte-identical'
    )
    with (folder / results).open(newline='', encoding='utf-8') as stream:
        (summary,) = csv.DictReader(stream)
    assert (summary['point'], summary['fit_result.success']) == ('fit', 'True')
    assert int(summary['fit_result.iterations']) == fit.iterations
    # The summary has no strain coefficient. The unit-sensitive table identifies itself.
    assert not any('microstructure_strain_coefficient.' in key for key in summary)
    check_fit_bank_units(folder / banks, project, phases)

    project.save()  # A false outside-change warning would turn this into a refusal.
    analysis = (folder / 'analysis/analysis.edi').read_text('utf-8')
    assert '_edi.schema_version 8\n' in analysis
    for bank, phase in phases.items():
        text = (folder / f'experiments/{bank}.edi').read_text('utf-8')
        assert '_edi.schema_version 8\n' in text
        assert re.search(rf'^{phase} S040 [^ ]+e-\d+\(', text, re.MULTILINE)
    assert (folder / results).read_bytes() == after[results]
    assert (folder / banks).read_bytes() == after[banks]


def test_an_outside_edit_during_an_old_units_fit_still_refuses_save(tmp_path: Path) -> None:
    folder = tmp_path / 'project'
    old_units_fit_project(folder, 'single')
    project = edi.Project.load(folder)
    experiment = folder / 'experiments/pattern.edi'
    theirs = experiment.read_bytes() + b'\n# Another editor changed the saved experiment.\n'
    edits = []

    def external_edit(_iteration: object) -> None:
        if not edits:
            experiment.write_bytes(theirs)
            edits.append(True)

    fit = project.analysis.fit(on_iteration=external_edit)
    assert fit.converged and edits, 'The outside program writes during a real fit iteration'
    assert experiment.read_bytes() == theirs
    before_save = project_file_bytes(folder)
    with pytest.raises(edi.IoError, match=r'another program changed experiments/pattern\.edi'):
        project.save()
    assert project_file_bytes(folder) == before_save, 'The refusal writes nothing'


@pytest.fixture
def scan_in_old_units(tmp_path: Path) -> Path:
    folder = tmp_path / 'project'
    old_units_fit_project(folder, 'single')
    pattern = folder / 'experiments/pattern.edi'
    text = pattern.read_text('utf-8')
    assert 'LaMnO3 S400 0\n' in text
    pattern.write_text(text.replace('LaMnO3 S400 0\n', 'LaMnO3 S400 0.0300\n'), 'utf-8')
    bank = gemmi.cif.read_file(str(pattern)).sole_block()
    measured = bank.find(['_data.two_theta', '_data.intensity_meas', '_data.intensity_meas_su'])
    assert len(measured) > 100, 'The fixture has a real measured powder pattern'
    series = pattern.parent / 'scan'
    series.mkdir()
    xye = ''.join(' '.join(row) + '\n' for row in measured)
    for name in ('01.xye', '02.xye'):
        (series / name).write_text(xye, 'utf-8')
    (folder / 'analysis/analysis.edi').write_text(
        '_fitting_mode.type sequential\n\n'
        '_sequential_fit.data_dir experiments/scan\n'
        '_sequential_fit.file_pattern *.xye\n'
        '_sequential_fit.reverse false\n\n'
        '_edi.schema_version 3\n\n'
        'loop_\n'
        '_fit_parameter.id\n'
        '_fit_parameter.start_value\n'
        '_fit_parameter.start_uncertainty\n'
        '_fit_parameter.start_tied\n'
        'pattern.LaMnO3.microstructure_strain_coefficient.S040 1656.1781234 . .\n',
        'utf-8',
    )
    return folder


def scan_result_rows(table: bytes) -> list[dict[str, str]]:
    return list(csv.DictReader(table.decode('utf-8').splitlines()))


SCAN_RESULTS = Path('analysis/results.csv')
SCAN_NOTES = Path('analysis/scan-notes.csv')
SCAN_TABLES = {
    SCAN_RESULTS,
    SCAN_NOTES,
    Path('analysis/results_experiments.csv'),
    Path('analysis/results-provenance.csv'),
}
SCAN_START = 'start.pattern.microstructure_strain_coefficient.LaMnO3.S040.value'


def unchanged_scan_inputs(files: dict[Path, bytes], before: dict[Path, bytes]) -> None:
    changed = [
        str(path)
        for path in sorted(before.keys() | files.keys())
        if path not in SCAN_TABLES and before.get(path) != files.get(path)
    ]
    assert not changed, f'The scan changed saved project files: {changed}'


def saved_scan_coefficient(folder: Path, given: str = '0.0300') -> str:
    experiment = (folder / 'experiments/pattern.edi').read_text('utf-8')
    expected = Decimal(given) * Decimal('4e-12')
    assert '_edi.schema_version 8\n' in experiment, 'Save marks the converted experiment'
    (line,) = [row for row in experiment.splitlines() if row.startswith('LaMnO3 S400 ')]
    token = line.split()[-1]
    assert '(' not in token, 'The converted coefficient stays fixed'
    assert token == f'{expected:e}', 'Save keeps the exact decimal product and all given digits'
    return token


def save_scan_twice(project: edi.Project, folder: Path, table: bytes) -> None:
    project.save()
    spelling = saved_scan_coefficient(folder)
    assert (folder / SCAN_RESULTS).read_bytes() == table, 'Save retains the marked results'
    project.save()
    assert saved_scan_coefficient(folder) == spelling, 'A second Save keeps the converted text'
    assert (folder / SCAN_RESULTS).read_bytes() == table, 'A second Save retains the results'


@pytest.mark.parametrize('scan_first', [False, True], ids=['save', 'scan-then-save'])
def test_save_keeps_all_digits_of_a_converted_fixed_coefficient(
    scan_in_old_units: Path, *, scan_first: bool
) -> None:
    folder = scan_in_old_units
    path = folder / 'experiments/pattern.edi'
    given = '0.123456789'
    original = path.read_text('utf-8')
    previous_row = 'LaMnO3 S400 0.0300\n'
    assert original.count(previous_row) == 1, 'The fixture has one fixed strain coefficient'
    authored = original.replace(previous_row, f'LaMnO3 S400 {given}\n')
    path.write_text(authored, 'utf-8')
    project = edi.Project.load(folder)
    if scan_first:
        fitted = project.analysis.fit()
        assert fitted.converged, 'Both scan points finish before Save'
        assert path.read_text('utf-8') == authored, 'The scan keeps the original fixed digits'
    project.save()
    first = saved_scan_coefficient(folder, given)
    reopened = edi.Project.load(folder)
    reopened.save()
    assert saved_scan_coefficient(folder, given) == first, 'Reopening and saving keeps the product'


@pytest.mark.parametrize('stop_before_first_row', [True, False], ids=['before-row', 'after-row'])
def test_a_scan_leaves_the_project_in_its_saved_units(
    scan_in_old_units: Path, *, stop_before_first_row: bool
) -> None:
    folder = scan_in_old_units
    project = edi.Project.load(folder)
    before = project_file_bytes(folder)
    started = []
    first_result = []

    def starting(preamble: edi.ScanPreamble) -> None:
        started.append((preamble.total_files, preamble.completed_rows, project_file_bytes(folder)))

    def published(row: edi.ScanFileRecord) -> None:
        first_result.append((row, project_file_bytes(folder)))

    def stop() -> bool:
        return bool(started if stop_before_first_row else first_result)

    outcome = project.analysis.fit(
        on_scan_start=starting, on_file_complete=published, should_cancel=stop
    )
    assert outcome.status == edi.FitStatus.CANCELLED, 'Stop takes effect before the scan ends'
    ((num_files, completed_rows, at_start),) = started
    assert num_files == 2 and not completed_rows, 'The scan reaches its fresh two-point preamble'
    unchanged_scan_inputs(at_start, before)
    assert at_start.keys() == before.keys(), 'Starting a fresh scan creates no table'
    if stop_before_first_row:
        assert not first_result, 'No point writes a row before Stop'
        assert project_file_bytes(folder) == before, 'Stop leaves the whole project byte-identical'
        return

    ((record, published_files),) = first_result
    unchanged_scan_inputs(published_files, before)
    first_table = published_files[SCAN_RESULTS]
    assert Path(record.file_name).name == '01.xye' and record.converged
    (row,) = scan_result_rows(first_table)
    assert row['file_path'] == 'experiments/scan/01.xye' and row['fit_result.success'] == 'True'
    assert list(row)[-1] == '_edi.schema_version' and row['_edi.schema_version'] == '8'
    assert Decimal(row[SCAN_START]) == Decimal('1656.1781234') * Decimal('4e-12')
    assert (folder / SCAN_RESULTS).read_bytes() == first_table, 'Stop retains the first row'
    unchanged_scan_inputs(project_file_bytes(folder), before)

    save_scan_twice(project, folder, first_table)
    continue_after_saving(folder, first_table)


def continue_after_saving(folder: Path, first_table: bytes) -> None:
    opened = edi.Project.load(folder)
    seen, newly_fitted = [], []
    result = opened.analysis.fit(
        on_scan_start=lambda info: seen.append([row.file_name for row in info.completed_rows]),
        on_file_complete=lambda row: newly_fitted.append(row.file_name),
    )
    assert result.converged
    assert [[Path(name).name for name in prior] for prior in seen] == [['01.xye']]
    assert [Path(name).name for name in newly_fitted] == ['02.xye'], (
        'Continue recognizes the saved scan and fits only the remaining file'
    )
    completed = (folder / SCAN_RESULTS).read_bytes()
    assert completed.startswith(first_table), 'Continue keeps the first result byte for byte'
    assert [row['_edi.schema_version'] for row in scan_result_rows(completed)] == ['8', '8']


def check_converted_prefix(legacy: dict[str, str], converted: dict[str, str]) -> None:
    assert '_edi.schema_version' not in legacy
    assert list(converted)[-1] == '_edi.schema_version' and converted['_edi.schema_version'] == '8'
    for name, old in legacy.items():
        new = converted[name]
        if '.microstructure_strain_coefficient.' in name:
            assert Decimal(new) == Decimal(old) * Decimal('4e-12'), name
        elif new != old:
            assert re.fullmatch(r'-?\d+(?:\.\d+)?', old), name
            assert 'e-' in new and abs(Decimal(old)) < Decimal('1e-4'), name
            assert Decimal(new) == Decimal(old), name


def test_a_26_20_scan_converts_its_existing_results_only_once(scan_in_old_units: Path) -> None:
    folder = scan_in_old_units
    fixture = ROOT / 'tests/fixtures/plain_strain/scan-26-20'
    source = folder / 'experiments/scan/01.xye'
    shutil.copyfile(source, source.with_name('03.xye'))
    grid = source.read_text('utf-8').splitlines()
    source.with_name('00-negative.xye').write_text(
        ''.join(f'{line.split()[0]} -1 1\n' for line in grid), 'utf-8'
    )
    for table in (SCAN_RESULTS, SCAN_NOTES):
        shutil.copyfile(fixture / table.name, folder / table)
    (legacy,) = scan_result_rows((folder / SCAN_RESULTS).read_bytes())
    before = project_file_bytes(folder)
    project = edi.Project.load(folder)
    seen, newly_fitted = [], []

    def starting(info: edi.ScanPreamble) -> None:
        seen.append((
            [Path(row.file_name).name for row in info.completed_rows],
            (folder / SCAN_RESULTS).read_bytes(),
        ))

    project.analysis.fit(
        on_scan_start=starting,
        on_file_complete=lambda row: newly_fitted.append(row.file_name),
        should_cancel=lambda: bool(newly_fitted),
    )
    assert seen == [(['01.xye'], before[SCAN_RESULTS])], (
        'Continue recognizes the completed point before it migrates the old table'
    )
    assert [Path(name).name for name in newly_fitted] == ['02.xye']
    unchanged_scan_inputs(project_file_bytes(folder), before)
    converted_table = (folder / SCAN_RESULTS).read_bytes()
    first, added = scan_result_rows(converted_table)
    check_converted_prefix(legacy, first)
    assert added['file_path'] == 'experiments/scan/02.xye' and added['_edi.schema_version'] == '8'
    notes = (folder / SCAN_NOTES).read_bytes()
    assert scan_result_rows(notes) == scan_result_rows(before[SCAN_NOTES])
    # Before: the number of skipped files alone. After: the skipped file by its name too.
    assert project._scan_notes() == {
        'skipped': 1,
        'negative_points': len(grid),
        'refused': [],
        'empty': ['00-negative.xye'],
    }

    save_scan_twice(project, folder, converted_table)
    finished = []
    reopened = edi.Project.load(folder)
    reopened.analysis.fit(on_file_complete=finished.append)
    assert [Path(row.file_name).name for row in finished] == ['03.xye'], (
        'Continue fits just the pending point after Save'
    )
    assert (folder / SCAN_RESULTS).read_bytes().startswith(converted_table), (
        'No old cell converts twice'
    )
    assert (folder / SCAN_NOTES).read_bytes() == notes, 'Continue preserves the skip note'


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


def with_project_name(folder: Path, name: str | None) -> None:
    record = folder / 'project.edi'
    lines = record.read_text('utf-8').splitlines(keepends=True)
    kept = [line for line in lines if not line.startswith('_metadata.name')]
    if name is not None:
        value = '?' if name == '?' else f'"{name}"'
        kept.insert(1, f'_metadata.name {value}\n')
    record.write_text(''.join(kept), 'utf-8')


@pytest.mark.parametrize('kind', ['folder', 'record', 'archive'])
@pytest.mark.parametrize(
    'name',
    ['pd-neut-cwl_lamn-3t2', 'untitled_project', '', None, '?'],
    ids=['named', 'untitled', 'empty', 'missing', 'unknown'],
)
def test_a_changed_constraint_is_told_with_the_name_the_user_knows(
    kind: str, name: str | None, tmp_path: Path, capfd: pytest.CaptureFixture[str]
) -> None:
    folder = with_constraint(tmp_path / 'lamno3', 's004 = s040/10 + 20')
    with_project_name(folder, name)
    place, fallback = folder, folder.name
    if kind == 'archive':
        place = Path(shutil.make_archive(str(folder.parent / 'sent'), 'zip', folder))
        fallback = place.name
    elif kind == 'record':
        place = folder / 'project.edi'
    edi.Project.load(str(place))
    told = capfd.readouterr().err
    expected_name = fallback if not name or name == '?' else name
    expected = (
        "The units of size and strain changed, so the constraint 's004 = s040/10 + 20' "
        f"of the project '{expected_name}' now reads 's004 = s040/10 + 8e-11'. "
        'It means the same.'
    )
    assert expected in told, 'The migration names the saved project or its location'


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
