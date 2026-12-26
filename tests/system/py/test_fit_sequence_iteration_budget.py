"""Owner 19:30. Observe stage budgets through the actual fitter and its report."""

import re

import edi
import pytest

from tests.fixtures.assistant_sequence.determined_terms import (
    BACKGROUND_A,
    MOMENT_Z_START,
    SCALE,
    X,
    Y,
)
from tests.fixtures.assistant_sequence.finish_rule_projects import (
    RAISED_BUDGET,
    STAGE_CEILING,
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
    scale = next(row for row in report['stages'] if row['name'] == 'scale')
    assert scale['status'] == 'accepted' and attempts and attempts[0] > 0, (
        'The synthetic scale stage must issue an accepted real fit before the plateau'
    )
    assert scale.get('iterations') == attempts[0], (
        'The reported scale-stage count must equal the native fit progress count'
    )


@pytest.fixture(scope='module')
def catalogue_budget_runs(tmp_path_factory):
    folder = tmp_path_factory.mktemp('catalogue-stage-budget')
    return {case: run_budget_case(folder, case) for case in ('stage-ceiling', 'raised-budget')}


def test_stages_over_twenty_are_reported_and_do_not_stop_the_sequence(catalogue_budget_runs):
    report, _, _ = catalogue_budget_runs['raised-budget']
    one_fit = report.get('one_fit')
    assert one_fit and one_fit['stopping_rule'], (
        'The raised-budget witness must reach the closing comparison fit'
    )
    terminal = report['terminal_trials']
    # ADR-0124 gives the comparison its own stage, before its refit and the held parameters
    # that the end frees again, in the order they ran.
    after = next(
        (i for i, row in enumerate(terminal) if row['name'] == 'refit' or 'gain' in row),
        len(terminal),
    )
    rows = [
        *report['stages'],
        *terminal[:after],
        {**one_fit, 'name': 'one_fit', 'scope': ''},
        *terminal[after:],
    ]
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
    assert STAGE_CEILING < max(row['iterations'] for row in fitted) <= RAISED_BUDGET, (
        'The magnetic witness must run past the default limit within its raised project budget'
    )
    assert any(row['many_iterations'] for row in fitted[:-1]), (
        'An over-20 warning must allow a subsequent stage to run'
    )
    warnings = re.findall(r'Anomaly: this stage took (\d+) iterations', report['table'])
    assert sorted(map(int, warnings)) == sorted(
        row['iterations'] for row in fitted if row['many_iterations']
    ), 'The textual report must carry each flagged stage count as an anomaly'


def test_stage_ceiling_hands_back_the_last_accepted_result_without_closing_fit(
    catalogue_budget_runs,
):
    report, attempts, project = catalogue_budget_runs['stage-ceiling']
    assert report['status'] == 'handed_back' and not report['project_restored'], (
        'Hitting the stage ceiling must publish the prior accepted stage rather than continue'
    )
    assert not report.get('one_fit') and not any(
        row.get('iterations') for row in report['terminal_trials']
    ), 'The ceiling must end the sequence before its terminal comparison fits'
    stages = report['stages']
    exhausted = next((row for row in stages if row.get('iterations') == STAGE_CEILING), None)
    assert exhausted is not None and exhausted['name'] == 'magnetic', (
        'The public D20 starting project must exercise the ceiling in its magnetic stage'
    )
    assert exhausted['many_iterations'] is True, (
        'The exhausted magnetic stage must record its ceiling anomaly in the report'
    )
    fits = report['fits']
    magnetic = [
        fit['iterations']
        for fit in fits
        if (fit['stage'], fit['scope']) == (exhausted['name'], exhausted['scope'])
    ]
    assert magnetic and sum(magnetic) == STAGE_CEILING, (
        'The strict-stop witness must spend its ceiling across the magnetic stage attempts'
    )
    assert fits[-1]['stage'] == exhausted['name'] and attempts[-len(magnetic) :] == magnetic, (
        'The last native attempts must exhaust the magnetic stage and then stop'
    )
    previous = next(
        (
            row
            for row in reversed(stages[: stages.index(exhausted)])
            if row['status'] in {'accepted', 'reduced'}
        ),
        None,
    )
    assert previous is not None and report['reduced_chi_square'] == pytest.approx(
        previous['chi_square_after'], rel=1e-8
    ), 'The published objective must be the one from the last accepted stage before the ceiling'
    moment = next(row for row in project.structures['cosio'].atom_site_moment if row.id == 'Co1')
    assert moment.crystalaxis_z.value == MOMENT_Z_START, (
        'The adopted model must retain the pre-magnetic Co1 Z value after the capped fit'
    )


def test_missing_uncertainty_holds_an_unidentifiable_scale_without_inventing_a_solver_end(
    tmp_path,
):
    scales = {SCALE, TWIN_SCALE}
    report, _, _ = run_budget_case(tmp_path, 'singular-scales', sorted(scales))
    scale = next(row for row in report['stages'] if row['name'] == 'scale')
    assert scales <= set(scale['tried']), (
        'The identical-phase witness must try both linearly dependent scale directions'
    )
    rows = [report, *report['stages'], *report['terminal_trials'], report.get('one_fit') or {}]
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


def test_exact_fit_with_zero_uncertainty_is_undetermined(tmp_path):
    report, _, _ = run_budget_case(tmp_path, 'zero-uncertainty', [BACKGROUND_A])
    background = next(row for row in report['stages'] if row['name'] == 'background')
    assert BACKGROUND_A in background['tried'], (
        'The exact three-observation constant witness must reach its fitted stage'
    )
    assert BACKGROUND_A not in background['accepted'] and BACKGROUND_A in {
        row['path'] for row in report['held']
    }, 'The exact constant fit has zero residual variance and must be held as undetermined'
