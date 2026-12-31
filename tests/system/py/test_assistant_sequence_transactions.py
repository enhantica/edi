"""Observe fit attempts and publication on the public sequence entry point."""

import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.after_first_fit import check_what_follows
from tests.fixtures.assistant_sequence.oracles import CASES

LBCO = CASES / 'pd-neut-cwl_lbco-hrpt/project'
X = 'experiment.instrument_profile.broad_lorentz_x'
Y = 'experiment.instrument_profile.broad_lorentz_y'


# Real HRPT observations. The previous rollback window was 48 to 95 degrees.
# The 52 to 93 degree window crosses the revised boundary on the initial fit and
# again on an ordinary fit started from the restored X-only solution.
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


def fitted_without_a_negative_x(project):
    """Fit X and Y with plain fits; a negative X is held at zero and Y is fitted alone."""
    for parameter in project.parameters:
        parameter.free = False
    peak = project.experiments[0].instrument_profile
    peak.broad_lorentz_x.free = True
    ordinary_trial(project)
    peak.broad_lorentz_y.value, peak.broad_lorentz_y.free = 0.0, True
    fit, _ = ordinary_trial(project)
    held = peak.broad_lorentz_x.value < 0
    if held:
        peak.broad_lorentz_x.value, peak.broad_lorentz_x.free = 0.0, False
        peak.broad_lorentz_y.value = 0.0
        fit, _ = ordinary_trial(project)
    settled, _ = ordinary_trial(project)
    return held, fit, settled


@pytest.mark.parametrize(
    'window',
    [ROLLBACK],
    ids=['strong-negative-pair'],
)
def test_a_negative_x_is_held_at_zero_and_y_fitted_without_it(tmp_path, window):
    project = profile_project(tmp_path / 'project', window)
    original = peak_state(project)

    def observe(_):
        assert peak_state(project) == original, 'No fit on the way changes the project'

    report = project.fit_sequence(givens={'subset': [X, Y]}, on_iteration=observe)
    assert report['status'] == 'completed', 'The run ends with a result'
    check_what_follows(report)
    row = report['stages'][0]
    assert set(row['tried']) == {X, Y}, 'It frees both terms'
    witness = profile_project(tmp_path / 'witness', window)
    held, fit, settled = fitted_without_a_negative_x(witness)
    assert held is (window is not None), 'Only the narrowed windows must drive X below zero'
    if held:
        assert row['accepted'] == [Y] and f'negative:{X}' in row['reason'], (
            'The row names the negative term'
        )
        assert [(row['path'], row['rule'], row['value']) for row in report['held']] == [
            (X, 'negative', 0)
        ], 'ADR-0124: a negative Lorentzian term must be held at zero'
    else:
        assert row['status'] == 'accepted' and not report['held'], (
            'Two determined positive terms must both stay free'
        )
        (pair,) = fit.correlations
        assert row['pair']['r'] == pytest.approx(pair.correlation, abs=1e-4), (
            'The row must report the correlation of the independent fit'
        )
    assert report['n_free'] == (1 if held else 2), 'Only the terms that are kept may be free'
    peak = witness.experiments[0].instrument_profile
    fitted = (peak.broad_lorentz_x, peak.broad_lorentz_y)
    for actual, expected in zip(peak_state(project), fitted, strict=True):
        near = 0.01 * expected.uncertainty if expected.free else 0
        assert actual == (pytest.approx(expected.value, rel=0, abs=near), expected.free), (
            'The accepted terms must equal those of the independent fits'
        )
    assert report['reduced_chi_square'] == pytest.approx(settled.reduced_chi_square, rel=1e-6), (
        'No rejected fit may contribute to the accepted objective'
    )


@pytest.mark.parametrize('trial', [1, 2], ids=['original', 'reduced-retry'])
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
        'Cancellation must reach the explicitly selected first or reduced trial'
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


def test_a_term_that_took_a_displacement_below_zero_is_held_only_for_its_own_sign(tmp_path):
    project = dependent_displacement_project(tmp_path / 'sequence', window=ROLLBACK)
    report = project.fit_sequence(givens={'subset': [X, Y]})
    row, *again = report['stages']
    assert all(
        (later['name'], later['accepted']) == ('weak_terms', [])
        and later['status'] in {'undone', 'skipped'}
        for later in again
    ), 'What is held is only asked once more, and stays held'
    assert row['name'] == 'first_fit' and row['status'] in {'accepted', 'reduced'}, (
        'No fit is undone for a displacement below zero'
    )
    assert (set(row['tried']), row['reason']) == ({X, Y}, f'negative:{X}'), (
        'With the other term free, the driver itself turns negative, and only that is the reason'
    )
    assert row['accepted'] == [Y], 'The other term must still be fitted'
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
