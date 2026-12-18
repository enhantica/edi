"""Observe fit attempts and publication on the public sequence entry point."""

import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import CASES

LBCO = CASES / 'pd-neut-cwl_lbco-hrpt/project'
X = 'experiment.instrument_profile.broad_lorentz_x'
Y = 'experiment.instrument_profile.broad_lorentz_y'


# Real HRPT observations. The previous rollback window was 48 to 95 degrees.
# The 52 to 93 degree window crosses the revised boundary on the initial fit and
# again on an ordinary fit started from the restored X-only solution.
SHOULDER = (40, 105)
ROLLBACK = (52, 93)


def profile_project(destination, window=None):
    shutil.copytree(LBCO, destination)
    experiment = destination / 'experiments/hrpt.edi'
    if window is not None:
        lower, upper = window
        text = experiment.read_text(encoding='utf-8')
        experiment.write_text(
            text.replace('1 0 5\n', f'1 0 {lower}\n').replace('2 165 180\n', f'2 {upper} 180\n'),
            encoding='utf-8',
        )
    return edi.Project.load(destination)


def peak_state(project):
    peak = project.experiments[0].instrument_profile
    return tuple(
        (parameter.value, parameter.free)
        for parameter in (peak.broad_lorentz_x, peak.broad_lorentz_y)
    )


def ordinary_trial(project):
    objectives = []
    fit = project.analysis.fit(on_iteration=lambda row: objectives.append(row.reduced_chi_square))
    return fit, objectives


@pytest.mark.parametrize(
    'window',
    [None, SHOULDER, ROLLBACK],
    ids=['full-range-control', 'below-new-limit', 'strong-negative-pair'],
)
def test_profile_rollback_retries_x_once_from_the_previous_state(tmp_path, window):
    project = profile_project(tmp_path / 'project', window)
    original = peak_state(project)
    attempts = []

    def observe(row):
        if row.iteration == 1:
            attempts.append([])
        attempts[-1].append(row.reduced_chi_square)
        assert peak_state(project) == original, (
            'No trial, rejected fit or plateau check may publish an intermediate state'
        )

    report = project.fit_sequence(givens={'subset': [X, Y]}, on_iteration=observe)
    (profile,) = [row for row in report['stages'] if row['name'] == 'profile']
    assert set(profile['tried']) == {X, Y}, 'Both eligible Lorentzian terms must be tried together'
    assert report['status'] == 'completed' and report['reason'] == 'plateau', (
        'Each measured profile fixture must complete and reach the bounded plateau'
    )
    pair = profile['pair']
    assert {pair['first'], pair['second']} == {X, Y}, (
        'The engine covariance must identify the intended pair'
    )
    if window != ROLLBACK:
        assert (
            -0.99 <= pair['r'] < 0 and not profile['undone'] and profile['status'] == 'accepted'
        ), 'A pair that stays within the new correlation limit must be retained'
        if window == SHOULDER:
            assert pair['r'] < -0.95, (
                'The shoulder must distinguish the new limit from the old one'
            )
        assert set(profile['accepted']) == {X, Y} and report['n_free'] == 2, (
            'Both directions must remain free in the control'
        )
        assert len(attempts) == 2, 'The control runs only the original fit and same-set plateau'
        return

    assert pair['r'] < -0.99 and profile['undone'] and profile['status'] == 'reduced', (
        'The narrowed window must exercise an undo at the new negative correlation limit'
    )
    assert profile['accepted'] == [X] and peak_state(project)[1] == (original[1][0], False), (
        'Only lower-order X may survive; Y must regain its original value and be held'
    )
    assert len(attempts) == 4 and report['n_free'] == 1, (
        'Count the initial fit, reduced fit, one whole-model retry and reduced-set plateau'
    )

    witness = profile_project(tmp_path / 'witness', window)
    for parameter in witness.parameters:
        parameter.free = False
    peak = witness.experiments[0].instrument_profile
    peak.broad_lorentz_x.free = True
    _, reduced = ordinary_trial(witness)
    retained_x = peak.broad_lorentz_x.value
    peak.broad_lorentz_y.free = True
    whole, retried = ordinary_trial(witness)
    assert (
        len(whole.correlations) == 1
        and whole.correlations[0].correlation < -0.99
        and peak.broad_lorentz_y.value != original[1][0]
    ), 'The independently repeated whole-model fit must change Y but still cross the limit'
    peak.broad_lorentz_x.value = retained_x
    peak.broad_lorentz_y.value = original[1][0]
    peak.broad_lorentz_y.free = False
    plateau, settled = ordinary_trial(witness)
    for actual, expected in zip(attempts[1:], (reduced, retried, settled), strict=True):
        assert actual == pytest.approx(expected, rel=1e-10), (
            'Each retry and plateau must start from the last accepted fit state'
        )
    assert peak_state(project)[0] == pytest.approx(peak_state(witness)[0]), (
        'The surviving X must equal the independent reduced fit and plateau'
    )
    assert report['reduced_chi_square'] == pytest.approx(plateau.reduced_chi_square), (
        'The rejected whole-model retry must contribute no values to the accepted objective'
    )


@pytest.mark.parametrize(
    'trial', [1, 2, 3], ids=['original', 'reduced-retry', 'whole-model-retry']
)
def test_cancel_during_profile_trial_restores_original_values_and_flags(tmp_path, trial):
    project = profile_project(tmp_path / 'project', ROLLBACK)
    original = peak_state(project)
    visits = []

    def observe(row):
        visits.append(row.iteration)

    report = project.fit_sequence(
        givens={'subset': [X, Y]},
        on_iteration=observe,
        should_cancel=lambda: visits.count(1) >= trial,
    )
    assert visits.count(1) == trial, (
        'Cancellation must reach the explicitly selected original, reduced or whole-model trial'
    )
    assert report['status'] == 'cancelled' and report['project_restored'], (
        'Cancelling an in-flight sequence must report restored project state'
    )
    assert peak_state(project) == original, (
        'Cancellation must restore both pre-sequence numbers and free flags'
    )


def test_mixed_site_creates_the_missing_tie_before_displacement_fit(tmp_path):
    destination = tmp_path / 'project'
    profile_project(destination)
    analysis = destination / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    analysis.write_text(text.split('loop_', 1)[0], encoding='utf-8')
    project = edi.Project.load(destination)
    assert not list(project.analysis.constraints), (
        'The mixed-site fixture must start without a tie'
    )
    sites = {site.id: site for site in project.structures[0].atom_sites}
    occupancies = {name: sites[name].occupancy.value for name in ('Ba', 'La')}
    report = project.fit_sequence(givens={'subset': ['structure.atom_sites[La].adp_iso']})
    assert report['status'] == 'completed' and report['relations_added'], (
        'Fitting the mixed site must create a shared displacement relation before publication'
    )
    analysis = project.analysis
    assert len(analysis.constraints) == 1, 'The accepted project must have one mixed-site tie'
    assert sites['Ba'].adp_iso.value == sites['La'].adp_iso.value, (
        'Both occupants must acquire the common fitted isotropic displacement'
    )
    assert {name: sites[name].occupancy.value for name in occupancies} == occupancies, (
        'Adding a displacement tie must preserve the original mixed-site occupancies'
    )


def dependent_displacement_project(destination, *, window=None):
    profile_project(destination, window)
    analysis = destination / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    text = text.replace(
        'biso_Ba lbco.atom_site.Ba.adp_iso\n',
        'biso_Ba lbco.atom_site.Ba.adp_iso\nx hrpt.instrument_profile.broad_lorentz_x\n',
    ).replace('biso_Ba = biso_La', 'biso_Ba = 0.00005 - 0.001 * x')
    analysis.write_text(text, encoding='utf-8')
    return edi.Project.load(destination)


def barium_displacement(project):
    return next(site for site in project.structures[0].atom_sites if site.id == 'Ba').adp_iso


def check_physical_hand_back(report, name, drivers, stage_failure, closing_failure):
    (stage,) = [row for row in report['stages'] if row['name'] == name]
    assert (
        report['status'] == stage['status'] == 'handed_back'
        and report['reason'] == stage['reason'] == stage_failure
        and stage['tried'] == drivers
        and stage['accepted'] == []
    ), 'The stage must identify the nonphysical dependent and publish no trial driver'
    closing = report['one_fit']
    assert (
        closing['status'] == 'rejected'
        and closing['reason'] == closing_failure
        and closing['tried'] == drivers
        and closing['accepted'] == []
    ), 'The closing fit must independently refuse the same dependent before publication'


def test_changed_relation_dependent_can_block_a_profile_trial(tmp_path):
    project = dependent_displacement_project(tmp_path / 'sequence')
    before = barium_displacement(project).value
    assert before > 0 and not barium_displacement(project).free, (
        'The changed dependent must start physical and outside the free population'
    )
    original = peak_state(project)
    visits = []
    report = project.fit_sequence(
        givens={'subset': [X]}, on_iteration=lambda record: visits.append(record.iteration)
    )
    assert visits and visits == list(range(1, len(visits) + 1)), (
        'The staged fit must try the driver once before the quiet closing comparison'
    )
    assert report['status'] == 'handed_back' and report['project_restored'], (
        'A relation-driven physical refusal must preserve the state before any accepted stage'
    )
    failure = 'check_failed:adp_iso:structure.atom_sites[Ba].adp_iso'
    check_physical_hand_back(report, 'profile', [X], f'reduced_set_failed:{failure}', failure)
    assert barium_displacement(project).value == before and peak_state(project) == original, (
        'No accepted copy may contain the physically invalid dependent or its trial driver'
    )


def test_failed_reduced_retry_hands_back_without_publishing_either_attempt(tmp_path):
    project = dependent_displacement_project(tmp_path / 'sequence', window=ROLLBACK)
    original = peak_state(project), barium_displacement(project).value
    visits = []
    report = project.fit_sequence(
        givens={'subset': [X, Y]}, on_iteration=lambda record: visits.append(record.iteration)
    )
    (profile,) = [row for row in report['stages'] if row['name'] == 'profile']
    assert profile['pair']['r'] < -0.99 and profile['undone'], (
        'The first real fit must pass its physical check and then reject the strong negative pair'
    )
    assert visits.count(1) == 2 and profile['accepted'] == [], (
        'A failed reduced attempt must hand back without a third fit or a plateau pass'
    )
    assert report['status'] == 'handed_back' and report['project_restored'], (
        'With no accepted stage the hand-back must recover the pre-sequence project'
    )
    assert (
        report['reason']
        == 'reduced_set_failed:check_failed:adp_iso:structure.atom_sites[Ba].adp_iso'
    ), 'The reduced fit must rerun the dependent displacement check before it can settle'
    assert (peak_state(project), barium_displacement(project).value) == original, (
        'Neither attempted fit may publish changed drivers, flags or dependent displacement'
    )


def test_changed_off_diagonal_checks_the_whole_dependent_tensor(tmp_path):
    destination = tmp_path / 'project'
    shutil.copytree(CASES / 'sc-neut-cwl_pr2nio4-5c2/project', destination)
    structure = next((destination / 'structures').glob('*.edi'))
    structure.write_text(
        structure.read_text(encoding='utf-8').replace(
            'O1 0() 0() 0() 0() 0 0', 'O1 0.00001 0.00001 0.00001 0 0 0'
        ),
        encoding='utf-8',
    )
    analysis = destination / 'analysis/analysis.edi'
    # A relative decrease cannot exceed the starting nonnegative objective.
    original_analysis = (
        analysis.read_text(encoding='utf-8')
        + '\n_minimizer.stop_rules chi_square_change\n_minimizer.chi_square_tolerance 1\n'
    )
    relations = (
        '\nloop_\n_alias.id\n_alias.parameter_unique_name\n'
        'scale llb_5c2.linked_structure.pr2nio4.scale\n'
        'b12 pr2nio4.atom_site_aniso.O1.adp_12\n'
        "loop_\n_constraint.expression\n'b12 = {slope} * (scale - 4)'\n"
    )

    def load(slope):
        analysis.write_text(original_analysis + relations.format(slope=slope), encoding='utf-8')
        project = edi.Project.load(destination)
        tensor = next(row for row in project.structures[0].atom_site_aniso if row.id == 'O1')
        scale = project.experiments[0].linked_structures[0].scale
        terms = (scale, tensor.adp_11, tensor.adp_22, tensor.adp_33, tensor.adp_12)
        return project, terms

    def state(terms):
        return tuple((term.value, term.free) for term in terms)

    givens = {'subset': ['experiment.linked_structures[pr2nio4].scale']}
    control, control_terms = load(1e-8)
    result = control.fit_sequence(givens=givens)
    assert result['status'] == 'completed' and abs(control_terms[-1].value) < 1e-5, (
        'The shallow relation is a physical control for the same measured scale fit'
    )
    project, terms = load(1e-4)
    before = state(terms)
    assert before[0][0] == 4 and before[1:] == ((1e-5, False),) * 3 + ((0, False),), (
        'The test must start with a positive diagonal tensor and held off-diagonal term'
    )
    assert abs(1e-4 * (control_terms[0].value - 4)) > 1e-5, (
        'The observed scale displacement is enough to make the strong relation indefinite'
    )
    visits = []
    report = project.fit_sequence(
        givens=givens, on_iteration=lambda record: visits.append(record.iteration)
    )
    assert visits == [1], (
        'The declared chi-square rule must stop the scale stage after one visible iteration'
    )
    assert (
        next(row for row in report['stages'] if row['name'] == 'scale')['stopping_rule']
        == 'chi_square_change'
    ), 'The scale stage must stop on the declared rule before validation'
    check_physical_hand_back(
        report,
        'scale',
        givens['subset'],
        'check_failed:adp_tensor:structure.atom_site_aniso[O1]',
        'check_failed:adp_tensor:structure.atom_site_aniso[O1]',
    )
    assert report['project_restored'] and state(terms) == before, (
        'A refused tensor must restore all displacement values and flags and the driver'
    )
