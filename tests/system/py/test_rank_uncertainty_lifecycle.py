"""Fitted uncertainty belongs to a result, including after selection and reload."""

import csv
import json
import math

import edi
import pytest

from tests.fixtures.rank_deficiency.lifecycles import materialize

COEF = 'experiment.background[1].coef'
ROW = 'experiment.background.1.coef'
COEFS = {'experiment.background.1.coef', 'experiment.background.2.coef'}


def report_rows(project, names, *, fitted=True):
    model = json.loads(project.report.model(excluded=['data', 'reflections']).to_json())
    assert model['fitted'] is fitted, 'The parameter table reads the requested fitted state'
    rows = {r['unique_name']: r for r in model['parameters'] if r['unique_name'] in names}
    assert set(rows) == names and all(r['free'] for r in rows.values()), (
        'The table contains the independently named free coefficients'
    )
    return rows


@pytest.mark.parametrize('surface', ['text', 'model'])
def test_exact_full_rank_fit_labels_zero_uncertainty(tmp_path, surface):
    project = edi.Project.load(materialize(tmp_path / 'perfect', 'perfect'))
    result = project.analysis.fit()
    assert result._rank_deficiency == 0 and result.uncertainty[COEF] == 0.0, (
        'The exact constant observations give full rank with zero residual variance'
    )
    assert result.values[COEF] == 4.0, 'The fit preserves the exact observed constant'
    if surface == 'text':
        row = next(
            line for line in edi.parameter_table(result, project).splitlines() if COEF in line
        )
        shown = row.casefold()
    else:
        row = report_rows(project, {'experiment.background.1.coef'})[
            'experiment.background.1.coef'
        ]
        shown = row.get('su_cell', '').casefold()
    assert 'undetermined' in shown, 'A fitted exact zero s.u. reads undetermined'


@pytest.mark.parametrize('surface', ['text', 'model'])
def test_live_near_fit_labels_absent_named_uncertainties(tmp_path, surface):
    project = edi.Project.load(materialize(tmp_path / 'near', 'near'))
    fit = project.analysis.fit()
    paths = {f'experiment.background[{index}].coef' for index in (1, 2)}
    assert set(fit._undetermined_columns) == set(fit.uncertainty) == paths, (
        'The actual near-null fit names both analytic participants'
    )
    assert all(math.isnan(su) for su in fit.uncertainty.values()), (
        'Both returned uncertainty cells carry the non-finite result'
    )
    assert all(
        term.coef.uncertainty is None
        for term in project.experiments['experiment'].background_terms
    ), 'The live model has absent uncertainties for the very same fitted coefficients'
    if surface == 'text':
        table = edi.parameter_table(fit, project).splitlines()
        shown = [next(line for line in table if path in line) for path in sorted(paths)]
    else:
        shown = [row.get('su_cell', '') for row in report_rows(project, COEFS).values()]
    assert all('undetermined' in cell.casefold() for cell in shown), (
        'The actual fitted coefficients read undetermined on both live table forms'
    )


def test_unfitted_free_coefficient_has_no_uncertainty_warning(tmp_path):
    project = edi.Project.load(materialize(tmp_path / 'perfect', 'perfect'))
    row = report_rows(project, {'experiment.background.1.coef'}, fitted=False)
    assert (
        'undetermined' not in row['experiment.background.1.coef'].get('su_cell', '').casefold()
    ), 'A free flag before any fit does not claim that covariance was undetermined'


def test_free_coefficient_outside_the_latest_fit_has_no_warning(tmp_path):
    project = edi.Project.load(materialize(tmp_path / 'near', 'near'))
    second = project.experiments['experiment'].background_terms[1].coef
    second.free = False
    result = project.analysis.fit()
    assert set(result.uncertainty) == {COEF}, 'The latest fit used only its first coefficient'
    second.free = True
    key = 'experiment.background.2.coef'
    row = report_rows(project, {key})[key]
    assert 'undetermined' not in row.get('su_cell', '').casefold(), (
        'Adding a free parameter after the fit does not invent a covariance outcome for it'
    )


@pytest.mark.parametrize('case', ['scan', 'scan-zero'])
def test_selected_scan_row_retains_its_uncertainty_warning(tmp_path, case):
    root = materialize(tmp_path / case, case)
    project = edi.Project.load(root)
    project.analysis.fit()
    with (root / 'analysis/results.csv').open(newline='') as stream:
        first, later = csv.DictReader(stream)
    assert first['file_path'].endswith('first.xy'), (
        'The first measured point is the warning witness'
    )
    zero = case.endswith('zero')
    column = 'experiment.background.1.coef.uncertainty'
    first_su = float(first[column])
    assert first_su == 0.0 if zero else math.isnan(first_su), (
        'The fitted CSV retains the independently predicted uncertainty of the first point'
    )
    assert float(later[column]) > 0, 'The terminal point is a finite-s.u. selection control'
    project.analysis.template_file = 'first.xy'
    assert project.analysis.template_file.endswith('first.xy'), (
        'The report selects the earlier fitted file with undetermined uncertainty'
    )
    rows = report_rows(project, {ROW} if case.endswith('zero') else COEFS)
    assert all(r.get('su_cell', '').casefold() == 'undetermined' for r in rows.values()), (
        'The selected real scan fit labels each coefficient with undetermined uncertainty'
    )


@pytest.mark.parametrize('case', ['perfect', 'near', 'joint', 'pooled'])
def test_saved_fitted_coefficient_keeps_its_uncertainty_warning(tmp_path, case):
    project = edi.Project.load(materialize(tmp_path / case, case))
    result = project.analysis.fit()
    names = (
        {ROW}
        if case == 'perfect'
        else COEFS
        if case == 'near'
        else {f'{bank}.background.{index}.coef' for bank in ('alpha', 'omega') for index in (1, 2)}
    )
    assert len(result.uncertainty) == len(names) and all(
        math.isnan(su) if case != 'perfect' else su == 0.0 for su in result.uncertainty.values()
    ), 'The real fit supplies undetermined uncertainty for every authored coefficient'
    project.report.html = False
    project.save_as(tmp_path / 'saved')
    reopened = edi.Project.load(tmp_path / 'saved')
    for bank in reopened.experiments.values():
        for term in bank.background_terms:
            assert term.coef.start_value is not None, 'A saved coefficient retains its fit start'
            assert term.coef.uncertainty == (0.0 if case == 'perfect' else None), (
                'Project reload preserves the zero or absent uncertainty representation'
            )
    rows = report_rows(reopened, names)
    assert all(r.get('su_cell', '').casefold() == 'undetermined' for r in rows.values()), (
        'The saved fit retains the labels of its undetermined fitted uncertainties on reopen'
    )


@pytest.mark.parametrize('case', ['joint', 'pooled', 'joint-zero', 'pooled-zero'])
def test_multibank_result_displays_each_dropped_coefficient(tmp_path, case):
    project = edi.Project.load(materialize(tmp_path / case, case))
    result = project.analysis.fit()
    zero = case.endswith('zero')
    indices = [1] if zero else [1, 2]
    paths = {
        f'experiments[{bank}].background[{index}].coef'
        for bank in ('alpha', 'omega')
        for index in indices
    }
    assert set(result.uncertainty) == paths, 'Both bank fits return the authored coefficients'
    assert all(su == 0.0 if zero else math.isnan(su) for su in result.uncertainty.values()), (
        'The real bank fits yield the prescribed exact-zero or null-space uncertainties'
    )
    names = {f'{bank}.background.{index}.coef' for bank in ('alpha', 'omega') for index in indices}
    rows = report_rows(project, names)
    assert all(r.get('su_cell', '').casefold() == 'undetermined' for r in rows.values()), (
        'The installed multibank fit record labels every fitted coefficient on a dropped direction'
    )


def test_measured_only_rank_names_match_the_returned_uncertainties(tmp_path):
    project = edi.Project.load(materialize(tmp_path / 'measured-only', 'measured-only'))
    result = project.analysis.fit()
    paths = {f'experiments[omega].background[{index}].coef' for index in (1, 2)}
    assert set(result.values) == set(result.uncertainty) == paths, (
        'The measured-only fit reports the two coefficients of the non-first measured bank'
    )
    assert set(result._undetermined_columns) == paths, (
        'Rank names use the same parent-project paths as the uncertainty mapping'
    )


@pytest.mark.parametrize(('case', 'value'), [('equal', 2.0), ('below', 1.875)])
def test_stage_determination_commits_equality_or_restores_the_start(tmp_path, case, value):
    root = materialize(tmp_path / case, case)
    control = materialize(tmp_path / 'trial' / case, case)
    trial = edi.Project.load(control).analysis.fit()
    assert trial.values[COEF] == value and trial.uncertainty[COEF] == 1.0, (
        'The real constant fit hits its analytically authored significance'
    )
    project = edi.Project.load(root)
    coefficient = project.experiments['experiment'].background_terms[0].coef
    start = coefficient.value
    assert start != value, 'A held fit can be distinguished from a committed change in value'
    report = project.fit_sequence(givens={'subset': [COEF]})
    assert any(COEF in stage['tried'] for stage in report['stages']), (
        'A real stage releases the authored constant coefficient'
    )
    held = {row['path'] for row in report['held']}
    if case == 'equal':
        assert COEF not in held and coefficient.free and coefficient.value == value, (
            'The owner rule keeps a released coefficient at exactly twice its s.u.'
        )
    else:
        assert COEF in held and not coefficient.free and coefficient.value == start, (
            'A coefficient below twice its s.u. is held and restored to its actual start value'
        )
