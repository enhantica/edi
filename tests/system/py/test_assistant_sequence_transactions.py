"""Observe fit attempts and publication on the public sequence entry point."""

import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import CASES

LBCO = CASES / 'pd-neut-cwl_lbco-hrpt/project'
X = 'experiment.peak.broad_lorentz_x'
Y = 'experiment.peak.broad_lorentz_y'


def profile_project(destination, narrow):
    shutil.copytree(LBCO, destination)
    experiment = destination / 'experiments/hrpt.edi'
    if narrow:
        text = experiment.read_text(encoding='utf-8')
        experiment.write_text(
            text.replace('1 0 5\n', '1 0 48\n').replace('2 165 180\n', '2 95 180\n'),
            encoding='utf-8',
        )
    return edi.Project.load(destination)


def peak_state(project):
    peak = project.experiments[0].peak
    return tuple(
        (parameter.value, parameter.free)
        for parameter in (peak.broad_lorentz_x, peak.broad_lorentz_y)
    )


@pytest.mark.parametrize(
    'narrow', [False, True], ids=['full-range-control', 'strong-negative-pair']
)
def test_profile_rollback_retries_x_once_from_the_previous_state(tmp_path, narrow):
    project = profile_project(tmp_path / 'project', narrow)
    original = peak_state(project)
    visits = []
    objectives = []

    def observe(row):
        visits.append(row.iteration)
        objectives.append(row.reduced_chi_square)
        assert peak_state(project) == original, (
            'No trial, rejected fit or plateau check may publish an intermediate state'
        )

    report = project.fit_sequence(givens={'subset': [X, Y]}, on_iteration=observe)
    (profile,) = [row for row in report['stages'] if row['name'] == 'profile']
    assert set(profile['tried']) == {X, Y}, 'Both eligible Lorentzian terms must be tried together'
    assert report['status'] == 'completed' and report['reason'] == 'plateau', (
        'Both profile fixtures must complete and reach the bounded plateau'
    )
    pair = profile['pair']
    assert {pair['first'], pair['second']} == {X, Y}, (
        'The engine covariance must identify the intended pair'
    )
    if narrow:
        assert pair['r'] < -0.95 and profile['undone'] and profile['status'] == 'reduced', (
            'The selected peak range must exercise rejection of a strong negative pair'
        )
        assert profile['accepted'] == [X] and peak_state(project)[1] == (original[1][0], False), (
            'Only lower-order X may survive; Y must regain its original value and be held'
        )
        witness = profile_project(tmp_path / 'witness', narrow)
        reference_objectives = []
        witness_report = witness.fit_sequence(
            givens={'subset': [X]},
            on_iteration=lambda row: reference_objectives.append(row.reduced_chi_square),
        )
        retry_at = [index for index, value in enumerate(visits) if value == 1][1]
        assert objectives[retry_at:] == pytest.approx(reference_objectives, rel=1e-10), (
            'The retry and plateau must follow the direct smaller fit from the original start'
        )
        assert peak_state(project)[0] == pytest.approx(peak_state(witness)[0]), (
            'The surviving X must equal a fit that starts directly from the accepted state'
        )
        assert report['reduced_chi_square'] == pytest.approx(
            witness_report['reduced_chi_square']
        ), 'The rejected trial must contribute no values to the accepted objective'
    else:
        assert (
            -0.95 <= pair['r'] < 0 and not profile['undone'] and profile['status'] == 'accepted'
        ), 'The full-range control must release both terms without a correlation retry'
        assert set(profile['accepted']) == {X, Y}, 'The control must keep both eligible terms'
    assert visits.count(1) == (3 if narrow else 2), (
        'Count the original fit, one allowed retry when needed, and one same-set plateau fit'
    )
    assert report['n_free'] == (1 if narrow else 2), (
        'The plateau must retain the fitted population that settled the profile stage'
    )


@pytest.mark.parametrize('trial', [1, 2], ids=['original', 'reduced-retry'])
def test_cancel_during_profile_trial_restores_original_values_and_flags(tmp_path, trial):
    project = profile_project(tmp_path / 'project', True)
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
        'Cancellation must reach the explicitly selected original or reduced-set trial'
    )
    assert report['status'] == 'cancelled' and report['project_restored'], (
        'Cancelling an in-flight sequence must report restored project state'
    )
    assert peak_state(project) == original, (
        'Cancellation must restore both pre-sequence numbers and free flags'
    )


def test_mixed_site_creates_the_missing_tie_before_displacement_fit(tmp_path):
    destination = tmp_path / 'project'
    profile_project(destination, False)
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


def dependent_displacement_project(destination):
    shutil.copytree(LBCO, destination)
    analysis = destination / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    text = text.replace(
        'biso_Ba lbco.atom_site.Ba.adp_iso\n',
        'biso_Ba lbco.atom_site.Ba.adp_iso\nx hrpt.peak.broad_lorentz_x\n',
    ).replace('biso_Ba = biso_La', 'biso_Ba = 0.00005 - 0.001 * x')
    analysis.write_text(text, encoding='utf-8')
    return edi.Project.load(destination)


def barium_displacement(project):
    return next(site for site in project.structures[0].atom_sites if site.id == 'Ba').adp_iso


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
    assert visits, 'The physically invalid candidate must reach the native fitter'
    assert report['status'] == 'handed_back' and report['project_restored'], (
        'A relation-driven physical refusal must preserve the state before any accepted stage'
    )
    assert report['reason'].startswith('check_failed:adp_iso'), (
        'A changed dependent Biso below zero must trigger the same check as a free Biso'
    )
    assert barium_displacement(project).value == before and peak_state(project) == original, (
        'No accepted copy may contain the physically invalid dependent or its trial driver'
    )
