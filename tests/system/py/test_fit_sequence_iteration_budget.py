"""Owner 19:30. Observe stage budgets through the actual fitter and its report."""

import re

import edi
import pytest

from tests.fixtures.assistant_sequence.determined_terms import (
    BACKGROUND_A,
    SCALE,
    X,
    Y,
)
from tests.fixtures.assistant_sequence.finish_rule_projects import (
    TWIN_SCALE,
    finish_rule_project,
)

WARNING_THRESHOLD = 20


def run_budget_case(folder, case, subset=None):
    project = edi.Project.load(finish_rule_project(folder, case))
    attempts = []

    def observe(record):
        if not attempts or record.iteration <= attempts[-1]:
            attempts.append(record.iteration)
        else:
            attempts[-1] = record.iteration

    givens = {'subset': subset} if subset is not None else None
    report = project.fit_sequence(givens=givens, on_iteration=observe)
    return report, attempts, project


def parameters_by_path(report):
    return {entry['path']: entry['value'] for entry in report['parameters']}


@pytest.mark.parametrize('limit', [1, 2])
def test_small_project_limit_keeps_the_default_accepted_fit(tmp_path, limit):
    # This synthetic profile needs more than two steps before it settles.
    subset = [SCALE, X, Y]
    baseline, attempts, _ = run_budget_case(tmp_path, 'default-budget', subset)
    report, _, _ = run_budget_case(tmp_path, f'small-budget-{limit}', subset)
    assert baseline['status'] == 'completed' and max(attempts) > 2, (
        'The unbounded control must settle and exercise more than either small project limit'
    )
    assert report['status'] == 'completed' and parameters_by_path(report) == pytest.approx(
        parameters_by_path(baseline), rel=1e-8, abs=1e-9
    ), f'The project limit {limit} must preserve the default sequence result and its fitted terms'
    assert report['reduced_chi_square'] == pytest.approx(
        baseline['reduced_chi_square'], rel=1e-8, abs=1e-9
    ), 'A project limit below the stage budget must preserve the accepted objective'


def test_stage_report_counts_the_iterations_observed_at_the_fit_boundary(tmp_path):
    report, attempts, _ = run_budget_case(tmp_path, 'default-budget', [SCALE])
    scale = next(row for row in report['stages'] if row['name'] == 'first_fit')
    assert scale['status'] == 'accepted' and attempts and attempts[0] > 0, (
        'The synthetic scale stage must issue an accepted real fit before the plateau'
    )
    assert scale.get('iterations') == attempts[0], (
        'The reported scale-stage count must equal the native fit progress count'
    )


@pytest.fixture(scope='module')
def raised_budget_run(tmp_path_factory):
    folder = tmp_path_factory.mktemp('catalogue-stage-budget')
    return run_budget_case(folder, 'raised-budget')


def check_iteration_counts(report):
    rows = report['stages']
    fitted = [row for row in rows if row.get('stopping_rule') and row['status'] != 'skipped']
    assert fitted and all(type(row.get('iterations')) is int for row in fitted), (
        'Each stage that reaches the solver must report its iteration count'
    )
    assert report.get('fits_indexed') is True, (
        'A current sequence report must declare the indices that identify the stage for each fit'
    )
    places = [fit.get('stage_index') for fit in report['fits']]
    assert all(type(index) is int and 0 <= index < len(rows) for index in places), (
        'Each fit must identify a real stage row, including when stage names repeat'
    )
    assert places == sorted(places), 'The indexed fits must follow the order of the stages'
    for index, row in enumerate(rows):
        attempts = [fit for fit in report['fits'] if fit['stage_index'] == index]
        assert all(fit['stage'] == row['name'] for fit in attempts) and sum(
            fit['iterations'] or 0 for fit in attempts
        ) == (row['iterations'] or 0), (
            f'Stage row {index} ({row["name"]}) must account for its own solver attempts'
        )
        assert row['status'] != 'skipped' or not attempts, (
            f'Skipped stage row {index} ({row["name"]}) must have no Fit attempt'
        )
    for row in fitted:
        assert row['many_iterations'] is (row['iterations'] > WARNING_THRESHOLD), (
            f'{row["name"]} must carry an anomaly exactly when its stage total exceeds 20'
        )
    warnings = re.findall(r'Anomaly: this step took (\d+) iterations', report['table'])
    assert sorted(map(int, warnings)) == sorted(
        row['iterations'] for row in fitted if row['many_iterations']
    ), 'The textual report must carry each flagged stage count as an anomaly'
    return fitted


def test_stages_over_twenty_are_reported_and_do_not_stop_the_sequence(raised_budget_run):
    report, _, _ = raised_budget_run
    first, *later = report['stages']
    assert (first['name'], first['status']) == ('first_fit', 'undone'), 'It ran out of iterations'
    assert 'not_converged:max_iterations' in first['reason'], 'Its row says so'
    assert report['status'] == 'completed' and any(row['name'] == 'weak_terms' for row in later), (
        'The groups follow, and the held parameter is tried once more after them'
    )
    fitted = check_iteration_counts(report)
    assert any(row['many_iterations'] for row in fitted[:-1]), (
        'An over-20 warning must allow a subsequent stage to run'
    )


def test_missing_uncertainty_holds_an_unidentifiable_scale_without_inventing_a_solver_end(
    tmp_path,
):
    scales = {SCALE, TWIN_SCALE}
    report, _, _ = run_budget_case(tmp_path, 'singular-scales', sorted(scales))
    scale = next(row for row in report['stages'] if row['name'] == 'first_fit')
    assert scales <= set(scale['tried']), (
        'The identical-phase witness must try both linearly dependent scale directions'
    )
    rows = [report, *report['stages']]
    ends = ' '.join(
        row.get(key) or ''
        for row in rows
        for key in ('status', 'reason', 'stopping_rule', 'first_stopping_rule')
    )
    assert not re.search(r'(?<![a-z])(?:singular|diverged)(?![a-z])', ends, re.IGNORECASE), (
        'An absent covariance must not invent a singular or diverged solver end'
    )
    held = scales & {row['path'] for row in report['held']}
    assert held and not held & set(scale['accepted']), (
        'A scale without an estimable uncertainty must be held instead of kept as determined'
    )


def test_a_constant_below_its_uncertainty_stays_fitted(tmp_path):
    report, _, _ = run_budget_case(tmp_path, 'constant-in-noise', [BACKGROUND_A])
    first = next(row for row in report['stages'] if row['name'] == 'first_fit')
    assert first['accepted'] == [BACKGROUND_A] and not report['held'], (
        'A background term is not held for being smaller than its uncertainty'
    )
    (fitted,) = report['parameters']
    assert (fitted['value'], fitted['su']) == pytest.approx((0.1, 3**-0.5), rel=1e-6), (
        'It has its closed-form value and uncertainty'
    )
