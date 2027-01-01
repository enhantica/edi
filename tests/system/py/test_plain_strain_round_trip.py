# SPDX-License-Identifier: BSD-3-Clause
from __future__ import annotations

import shlex
import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

TESTS = Path(__file__).parents[2]
PROJECT = TESTS / 'fixtures/projects/pd-neut-cwl_lamn-3t2/project'
STRAIN = (2 / 1_000_000) ** 2


def _coefficient(project: edi.Project, label: str):
    return next(
        row.value
        for row in project.experiments['pattern'].microstructure_strain_coefficients
        if row.basis_label == label
    )


def test_python_shows_the_full_fitted_strain_the_project_had_to_save(tmp_path: Path) -> None:
    root = tmp_path / 'project'
    shutil.copytree(PROJECT, root)
    bank = root / 'experiments/pattern.edi'
    # The constraint's radicand is positive at 1629.5 * STRAIN and negative at 6.52e-9.
    value, uncertainty = 1629.5 * STRAIN, 209.25 * STRAIN
    bank.write_text(
        bank
        .read_text('utf-8')
        .replace('_edi.schema_version 6', '_edi.schema_version 8')
        .replace('LaMnO3 S040 1656.178()', 'LaMnO3 S040 6.518e-9(837)'),
        'utf-8',
    )
    shutil.copyfile(
        TESTS / 'fixtures/plain_strain/exact_save_analysis.edi', root / 'analysis/analysis.edi'
    )
    project = edi.Project.load(root)
    source = _coefficient(project, 'S040')
    assert source.value == pytest.approx(value, rel=1e-14, abs=0), (
        'The full-precision fixture uses the independent Stephens value'
    )
    assert source.uncertainty == pytest.approx(uncertainty, rel=1e-14, abs=0), (
        'The full-precision fixture uses the independent Stephens standard uncertainty'
    )
    assert repr(_coefficient(project, 'S004')) == '<value = 0 Å⁻⁴ (free=False)>', (
        'The held zero still carries its unit and held flag'
    )
    project.calculate()
    saved = tmp_path / 'saved'
    project.save_as(saved)
    file_text = (saved / 'experiments/pattern.edi').read_text('utf-8')
    assert 'LaMnO3 S040 6.518e-9(840)' in file_text.splitlines(), (
        'The actual save keeps the exact fitted value and the two significant s.u. digits'
    )
    reopened = edi.Project.load(saved)
    for loaded in (project, reopened):
        parameter = _coefficient(loaded, 'S040')
        assert parameter.units == 'Å⁻⁴', 'The fitted coefficient has the plain Stephens unit'
        assert parameter.value == pytest.approx(value, rel=1e-14, abs=0), (
            'The full fitted value survives both adoption of the save and reopening'
        )
        assert repr(parameter) == '<value = 6.518e-9(840) Å⁻⁴ (free=True)>', (
            'Python shows the same full value and uncertainty as the field and the saved file'
        )


def _write_constraint_pair(
    tmp_path: Path, statement: str, target: float, enabled: str
) -> tuple[Path, Path]:
    root = tmp_path / 'legacy-folder'
    plain = tmp_path / 'plain-control'
    shutil.copytree(PROJECT, root)
    shutil.copytree(PROJECT, plain)
    file = Path('experiments/pattern.edi')
    template = (root / file).read_text('utf-8')
    # The size changed its unit too; only the strain differs between the two projects here.
    template = template.replace('isotropic stephens 0 0 0.033741()', 'isotropic stephens 0 0 0()')
    (root / file).write_text(
        template
        .replace('_edi.schema_version 6', '_edi.schema_version 7')
        .replace('LaMnO3 S040 1656.178()', 'LaMnO3 S040 1630()')
        .replace('LaMnO3 S004 0\n', 'LaMnO3 S004 500\n'),
        'utf-8',
    )
    (plain / file).write_text(
        template
        .replace('_edi.schema_version 6', '_edi.schema_version 8')
        .replace('LaMnO3 S040 1656.178()', 'LaMnO3 S040 6.52e-9()')
        .replace('LaMnO3 S004 0\n', f'LaMnO3 S004 {target:.16g}\n'),
        'utf-8',
    )
    with (root / 'analysis/analysis.edi').open('a', encoding='utf-8') as analysis:
        analysis.write(
            '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
            's040 pattern.microstructure_strain_coefficient.LaMnO3.S040.value\n'
            's004 pattern.microstructure_strain_coefficient.LaMnO3.S004.value\n'
            '\nloop_\n_constraint.id\n_constraint.expression\n_constraint.enabled\n'
            f's004 "{statement}" {enabled}\n'
        )
    return root, plain


def _saved_constraint(root: Path) -> list[str]:
    path = root / 'analysis/analysis.edi'
    (row,) = [
        shlex.split(line)
        for line in path.read_text('utf-8').splitlines()
        if line.startswith('s004 "')
    ]
    return row


def _assert_constraint_round_trip(
    tmp_path: Path, project: edi.Project, control: edi.Project, expected: float
) -> str:
    project.calculate()
    control.calculate()
    assert _coefficient(project, 'S004').value == pytest.approx(expected, rel=1e-12, abs=0), (
        'The constraint gives its independently converted target on first calculation'
    )
    curve = np.array(project.experiments['pattern'].data.intensity_calc, copy=True)
    finite = curve[np.isfinite(curve)]
    assert finite.size > 1 and np.ptp(finite) > 0, (
        'The legacy project calculates a nonconstant powder curve on its active points'
    )
    np.testing.assert_allclose(
        curve,
        control.experiments['pattern'].data.intensity_calc,
        rtol=1e-12,
        atol=1e-10,
        err_msg='The legacy calculation agrees with a held coefficient set in plain units',
    )
    saved = tmp_path / 'saved'
    project.save_as(saved)
    control_saved = tmp_path / 'plain-control-saved'
    control.save_as(control_saved)
    plain_reopened = edi.Project.load(control_saved)
    plain_reopened.calculate()
    reopened = edi.Project.load(saved)
    reopened.calculate()
    assert _coefficient(reopened, 'S004').value == pytest.approx(expected, rel=1e-12, abs=0), (
        'Reopening preserves the independently converted target and the disabled state'
    )
    np.testing.assert_allclose(
        reopened.experiments['pattern'].data.intensity_calc,
        plain_reopened.experiments['pattern'].data.intensity_calc,
        rtol=1e-12,
        atol=1e-10,
        err_msg='Both saved curves still agree with the same physical coefficient',
    )
    row = _saved_constraint(saved)
    saved_again = tmp_path / 'saved-again'
    reopened.save_as(saved_again)
    assert row == _saved_constraint(saved_again), (
        'Reopening and saving again preserve the converted constraint text and state'
    )
    return row[1]


@pytest.mark.parametrize(
    ('expression', 'converted', 'old_target', 'enabled'),
    [
        pytest.param('s040/10 + 20', 's040/10 + 8e-11', 1630 / 10 + 20, 'true', id='offset'),
        pytest.param('(s040/10 + 20)', '(s040/10 + 8e-11)', 1630 / 10 + 20, 'true', id='brackets'),
        pytest.param('-20 + s040/10', '-8e-11 + s040/10', -20 + 1630 / 10, 'true', id='sign'),
        pytest.param(
            'abs(-s040)/10 - 20', 'abs(-s040)/10 - 8e-11', 1630 / 10 - 20, 'true', id='abs'
        ),
        pytest.param('sqrt(400)', None, 20, 'true', id='constant-function'),
        pytest.param('s040/10 + 20', 's040/10 + 8e-11', 500, 'false', id='disabled'),
    ],
)
def test_a_converted_constraint_keeps_its_value_form_and_curve(
    tmp_path: Path,
    capfd: pytest.CaptureFixture[str],
    expression: str,
    converted: str | None,
    old_target: float,
    enabled: str,
) -> None:
    old = f's004 = {expression}'
    expected = old_target * STRAIN
    root, plain = _write_constraint_pair(tmp_path, old, expected, enabled)
    project = edi.Project.load(root)
    told = capfd.readouterr().err
    statement = _assert_constraint_round_trip(tmp_path, project, edi.Project.load(plain), expected)
    if converted is None:
        assert 'sqrt(' in statement, 'The saved constant expression retains its function call'
    else:
        assert statement == f's004 = {converted}', (
            'The saved constraint keeps its authored form while converting its units'
        )
    note = (
        f"The units of size and strain changed, so the constraint '{old}' "
        f"of the project 'pd-neut-cwl_lamn-3t2' now reads '{statement}'."
    )
    assert told.count(note) == 1, 'The message gives both forms and the saved project name once'
    assert str(tmp_path) not in told, 'The unit conversion message uses the saved project name'
