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


def released_one_at_a_time(project):
    """Fit X, then Y beside it; a negative X is held at zero and Y is fitted alone (ADR-0124)."""
    for parameter in project.parameters:
        parameter.free = False
    peak = project.experiments[0].instrument_profile
    peak.broad_lorentz_x.free = True
    _, alone = ordinary_trial(project)
    # A width starts at zero when its stage first releases it.
    peak.broad_lorentz_y.value, peak.broad_lorentz_y.free = 0.0, True
    fit, both = ordinary_trial(project)
    traces = [alone, both]
    held = peak.broad_lorentz_x.value < 0
    if held:
        peak.broad_lorentz_x.value, peak.broad_lorentz_x.free = 0.0, False
        peak.broad_lorentz_y.value = 0.0
        fit, retried = ordinary_trial(project)
        traces.append(retried)
    settled, _ = ordinary_trial(project)
    return held, fit, settled, traces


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
    assert report['status'] == 'completed' and report['reason'] == 'plateau', (
        'Each measured profile fixture must complete and reach the bounded plateau'
    )
    first, second = [row for row in report['stages'] if row['name'] == 'profile']
    assert (first['tried'], first['accepted'], first['status']) == ([X], [X], 'accepted'), (
        'ADR-0124: the lower-order term must be released alone in a stage of its own'
    )

    witness = profile_project(tmp_path / 'witness', window)
    held, fit, settled, traces = released_one_at_a_time(witness)
    for attempt, trace in zip(attempts, traces, strict=False):
        assert attempt == pytest.approx(trace, rel=1e-9), (
            'ADR-0124: each stage and its retry must start from the last accepted values'
        )
    assert len(attempts) > len(traces), 'A closing fit must follow the stages'
    assert held is (window is not None), 'Only the narrowed windows must drive X below zero'
    assert (second['tried'], second['accepted']) == ([Y], [Y]), (
        'ADR-0124: the second term must follow in the next stage'
    )
    if held:
        assert second['status'] == 'reduced' and second['undone'], (
            'A negative X must undo the stage that produced it'
        )
        assert second['reason'] == f'negative:{X}', 'The stage must name the negative term'
        assert [(row['path'], row['rule'], row['value']) for row in report['held']] == [
            (X, 'negative', 0)
        ], 'ADR-0124: a negative Lorentzian term must be held at zero'
    else:
        assert second['status'] == 'accepted' and not report['held'], (
            'Two determined positive terms must both stay free'
        )
        (pair,) = fit.correlations
        assert second['pair']['r'] == pytest.approx(pair.correlation, abs=1e-4), (
            'The stage must report the correlation of the independent fit'
        )
    assert report['n_free'] == (1 if held else 2), 'Only the terms that are kept may be free'
    peak = witness.experiments[0].instrument_profile
    fitted = (peak.broad_lorentz_x, peak.broad_lorentz_y)
    for actual, expected in zip(peak_state(project), fitted, strict=True):
        # Another closing fit moves a value by far less than its uncertainty.
        near = 0.01 * expected.uncertainty if expected.free else 0
        assert actual == (pytest.approx(expected.value, rel=0, abs=near), expected.free), (
            'The accepted terms must equal those of the independent fits'
        )
    assert report['reduced_chi_square'] == pytest.approx(settled.reduced_chi_square, rel=1e-6), (
        'No rejected fit may contribute to the accepted objective'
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


def test_a_relation_that_takes_a_displacement_below_zero_undoes_no_stage(tmp_path):
    witness = dependent_displacement_project(tmp_path / 'witness')
    for parameter in witness.parameters:
        parameter.free = False
    witness.experiments[0].instrument_profile.broad_lorentz_x.free = True
    ordinary_trial(witness)
    ordinary_trial(witness)
    expected = witness.experiments[0].instrument_profile.broad_lorentz_x
    dependent = barium_displacement(witness)
    assert dependent.value < -2 * dependent.uncertainty, (
        'An ordinary fit of the driver takes the dependent displacement clearly below zero'
    )
    project = dependent_displacement_project(tmp_path / 'sequence')
    assert barium_displacement(project).value > 0 and not barium_displacement(project).free, (
        'The dependent must start physical and outside the free population'
    )
    report = project.fit_sequence(givens={'subset': [X]})
    (stage,) = [row for row in report['stages'] if row['name'] == 'profile']
    assert (stage['status'], stage['tried'], stage['accepted']) == ('accepted', [X], [X]), (
        'No stage is undone for a displacement below zero'
    )
    near = 0.01 * expected.uncertainty
    assert peak_state(project)[0] == (pytest.approx(expected.value, rel=0, abs=near), True), (
        'The driver must end where an ordinary fit takes it'
    )
    assert barium_displacement(project).value == pytest.approx(
        dependent.value, rel=0, abs=0.01 * dependent.uncertainty
    ), 'The dependent must follow its driver below zero'
    (row,) = report['warnings']
    assert (row['kind'], row['structure'], row['atoms']) == ('negative_adp_iso', 'lbco', ['Ba']), (
        'The warning must name the atom whose displacement is negative'
    )
    assert (row['value'], row['su']) == (
        pytest.approx(dependent.value, rel=0.01),
        pytest.approx(dependent.uncertainty, rel=0.05),
    ), 'The warning must give the value of the dependent and the uncertainty that follows'
    assert (report['status'], report['reason']) == ('not_physical', 'negative_adp_iso'), (
        'A run that ends with a clearly negative displacement must not be called good'
    )


def test_a_term_that_took_a_displacement_below_zero_is_held_only_for_its_own_sign(tmp_path):
    project = dependent_displacement_project(tmp_path / 'sequence', window=ROLLBACK)
    report = project.fit_sequence(givens={'subset': [X, Y]})
    first, second = [row for row in report['stages'] if row['name'] == 'profile']
    assert (first['status'], first['tried'], first['accepted']) == ('accepted', [X], [X]), (
        'No stage is undone for a displacement below zero'
    )
    assert (second['status'], second['reason']) == ('reduced', f'negative:{X}'), (
        'With the other term free, the driver itself turns negative'
    )
    assert second['accepted'] == [Y], 'The other term must still be fitted'
    assert [(row['path'], row['rule'], row['value']) for row in report['held']] == [
        (X, 'negative', 0)
    ], 'ADR-0124: a negative Lorentzian term must be held at zero'
    assert (report['status'], report['warnings']) == ('completed', []), (
        'The dependent ends positive, so nothing is warned about'
    )
    witness = dependent_displacement_project(tmp_path / 'witness', window=ROLLBACK)
    for parameter in witness.parameters:
        parameter.free = False
    peak = witness.experiments[0].instrument_profile
    peak.broad_lorentz_x.value = 0.0
    peak.broad_lorentz_y.free = True
    ordinary_trial(witness)
    ordinary_trial(witness)
    x, y = peak_state(project)
    expected = peak.broad_lorentz_y
    assert x == (0.0, False), 'The refused driver must stay fixed'
    assert y == (pytest.approx(expected.value, rel=0, abs=0.01 * expected.uncertainty), True), (
        'The accepted term must equal that of an independent fit'
    )
    assert barium_displacement(project).value == pytest.approx(0.00005), (
        'The dependent must follow the held driver and stay physical'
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
