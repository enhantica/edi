# SPDX-License-Identifier: BSD-3-Clause
"""The fit sequence never ends worse than one fit of everything it set out to fit."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import (
    CERIA_STANDARD,
    plain_fit,
    stage_rule_project,
)

ROOT = Path(__file__).resolve().parents[3]
EXAMPLES = ROOT / 'docs/user/cli'
CASE = 'pd-neut-tof_ncaf-wish'


def _load(tmp_path: Path, name: str) -> edi.Project:
    target = tmp_path / name
    shutil.copytree(EXAMPLES / CASE / 'project', target)
    return edi.Project.load(str(target))


def test_auto_fit_ends_no_worse_than_one_fit_of_its_parameters(tmp_path):
    # The app's Auto fit runs on a project with nothing selected.
    auto = _load(tmp_path, 'auto')
    for parameter in auto.free_parameters:
        parameter.free = False
    report = auto.fit_sequence()

    one_fit = report['one_fit']
    assert one_fit is not None and one_fit['tried']
    if one_fit['status'] == 'accepted':
        assert report['reason'] == 'one_fit_lower'
        assert report['weighted_sum_of_squares'] == one_fit['weighted_sum_of_squares']
    elif one_fit['weighted_sum_of_squares'] is not None:
        assert report['weighted_sum_of_squares'] <= one_fit['weighted_sum_of_squares']


def test_a_stage_whose_refit_fails_is_undone_and_the_sequence_goes_on(tmp_path):
    # With nothing selected, the first WISH bank's widths run to NaN on the held-width refit.
    auto = _load(tmp_path, 'auto')
    for parameter in auto.free_parameters:
        parameter.free = False
    report = auto.fit_sequence()

    assert report['status'] == 'completed'
    undone = [stage for stage in report['stages'] if stage['status'] == 'undone']
    assert undone and all(stage['accepted'] == [] for stage in undone)
    failed = ('reduced_set_failed:', 'engine_refusal')
    assert any(reason in stage['reason'] for stage in undone for reason in failed)
    # The others tried one optional term that the data did not support.
    for stage in undone:
        if not any(reason in stage['reason'] for reason in failed):
            assert stage['retry_removed'] == stage['tried']
            told = ('undetermined:', 'negative:', 'not_lower:', 'no_remaining_subset')
            assert stage['reason'].startswith(told)
    later = {stage['name']: stage['status'] for stage in report['stages']}
    assert later['adp'] in {'accepted', 'reduced'}
    assert later['coordinates'] in {'accepted', 'reduced'}


def test_the_joint_ceria_example_ends_no_higher_than_without_the_limits(tmp_path):
    # Where the sequence ended when a fit did not yet follow the limits of the model. It then ended
    # at 4.6357 instead, because a held limit correlates U and V of the standard's Gaussian width
    # and the step of its Lorentzian term was undone for that.
    without_limits = 3.6166
    case = 'pd-xray-cwl_ceo2-round-robin'
    target = tmp_path / case
    shutil.copytree(EXAMPLES / case / 'project', target)
    project = edi.Project.load(str(target))
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The joint sequence runs to its end'
    held = {row['path']: row['rule'] for row in report['held']}
    widths = {path: rule for path, rule in held.items() if '.broad_lorentz_' in path}
    assert not widths, 'No Lorentzian term is given up for a correlation that a limit causes'
    assert report['reduced_chi_square'] <= without_limits, (
        'The limits of the model may not make the joint sequence end higher than without them'
    )
    # Regression pin, recorded on 25 December 2026: another path through the stages may end up to
    # 0.1 % away.
    assert report['reduced_chi_square'] == pytest.approx(3.5975, rel=1e-3), (
        'The joint sequence ends where it did when this was recorded'
    )


def test_the_sucrose_example_keeps_the_lorentzian_widths(tmp_path):
    # The sucrose example holds all its extracted intensities and fits the scale. As the peaks
    # widen, more reflections reach the range. Their free intensities used to hide the covariance
    # of a good fit, so both Lorentzian widths were given up and the sequence ended at 8.10.
    case = 'pd-xray-cwl_sucrose-11bm'
    projects = []
    for name in ('auto', 'plain'):
        shutil.copytree(EXAMPLES / case / 'project', tmp_path / name)
        project = edi.Project.load(str(tmp_path / name))
        for parameter in project.free_parameters:
            parameter.free = False
        projects.append(project)
    auto, one = projects
    report = auto.fit_sequence()
    assert report['status'] == 'completed', 'The sequence runs to its end'

    # The reference is one plain fit of every parameter the sequence tried, from the same start.
    tried = {path for stage in report['stages'] for path in stage['tried']}
    names = {path.rsplit('.', 1)[-1] for path in tried}
    assert {'broad_lorentz_x', 'broad_lorentz_y', 'scale'} <= names, (
        'The sequence tries both Lorentzian widths and the scale'
    )
    for parameter in one.parameters:
        parameter.free = parameter.name in names
    assert len(one.free_parameters) == len(tried), 'Both fits have the same parameters'
    plain = plain_fit(one, tmp_path / 'plain')
    assert all(row.uncertainty is not None for row in one.free_parameters), (
        'The plain fit gives every parameter an uncertainty'
    )

    for stage in report['stages']:
        if not any('.broad_lorentz_' in path for path in stage['tried']):
            continue
        # The plain fit determines both widths, so a missing covariance is no true reason.
        assert stage['status'] in {'accepted', 'reduced'} or stage['reason'].startswith((
            'negative:',
            'not_lower',
            'objective_rose',
            'undetermined:',
        )), f'{stage["tried"]} is kept or given up for a true reason, not {stage["reason"]}'
    plain_sum = plain.reduced_chi_square * (report['n_points'] - len(tried))
    # The two fits stop at slightly different points, so a tenth of a percent is allowed.
    assert report['weighted_sum_of_squares'] <= plain_sum * 1.001, (
        'The sequence ends no higher than one fit of the same parameters'
    )
    intensities = [row for row in auto.parameters if row.name == 'f_squared']
    assert intensities and not any(row.free for row in intensities), (
        'Every extracted intensity is still held after the sequence'
    )
    fitted = {row['path'].rsplit('.', 1)[-1] for row in report['parameters']}
    assert 'scale' in fitted, 'The scale is fitted in their place'


def test_the_ceria_standard_is_fitted_through_after_a_plain_fit(tmp_path):
    # The plain fit ends with a Gaussian width of zero. That limit correlates U and V, and the
    # sequence used to stop there, before the asymmetry and everything after it.
    folder = stage_rule_project(tmp_path, CERIA_STANDARD)
    project = edi.Project.load(folder)
    n_free = len(project.free_parameters)
    plain = plain_fit(project, folder)
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The sequence is not handed back'
    names = {row['name'] for row in report['stages']}
    assert {'asymmetry', 'adp', 'coordinates'} <= names, (
        'The sequence reaches the stages after the profile'
    )
    tried = {path.rsplit('.', 1)[-1] for row in report['stages'] for path in row['tried']}
    assert {'asym_fcj_sl', 'calib_sample_displacement'} <= tried, (
        'The aperture and the sample displacement are tried'
    )
    # The sums are compared: the sequence ends with fewer free parameters than the plain fit.
    plain_sum = plain.reduced_chi_square * (report['n_points'] - n_free)
    assert report['weighted_sum_of_squares'] <= plain_sum * (1 + 1e-6), (
        'The sequence ends no higher than the plain fit'
    )
    assert report['rwp'] <= plain.rwp * (1 + 1e-6), 'Rwp does not rise either'


def test_the_joint_steel_example_is_fitted_through_after_a_plain_fit(tmp_path):
    # A Lorentzian term that the plain fit had put at 4.99 used to be held at zero, which raised
    # chi-square by a tenth, and the sequence stopped.
    case = 'pd-neut-tof_ferrite-austenite-beer_joint'
    target = tmp_path / case
    shutil.copytree(EXAMPLES / case / 'project', target)
    project = edi.Project.load(str(target))
    n_free = len(project.free_parameters)
    plain = plain_fit(project, target)
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The sequence is not handed back'
    # The reduced chi-square divides by the number of points less the free parameters. The stages
    # free different numbers of them, so it changes from fit to fit although the pattern does not
    # (13.68 to 13.85 here). Rwp and the weighted sum of squares only follow the pattern.
    assert max(row['rwp'] for row in report['fits']) <= plain.rwp * (1 + 1e-6), (
        'No fit of the sequence ends higher than the plain fit'
    )
    plain_sum = plain.reduced_chi_square * (report['n_points'] - n_free)
    assert report['weighted_sum_of_squares'] <= plain_sum * (1 + 1e-6), (
        'The sequence ends no higher than the plain fit'
    )


def test_the_final_fit_keeps_one_displacement_for_a_shared_site(tmp_path):
    # La and Ba share a site. Without the example's own relation, each fit must tie them.
    case = 'pd-neut-cwl_lbco-hrpt'
    target = tmp_path / case
    shutil.copytree(EXAMPLES / case / 'project', target)
    project = edi.Project.load(str(target))
    project.analysis.constraints.remove('biso_Ba')
    for parameter in project.free_parameters:
        parameter.free = False
    sites = {site.id: site for site in project.structures['lbco'].atom_sites}
    sites['La'].adp_iso.free = True
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    assert len(report['relations_added']) == 1
    values = {site.id: site.adp_iso.value for site in project.structures['lbco'].atom_sites}
    assert values['La'] != 0.5
    assert values['Ba'] == values['La']
    # The following peer is not a direction of its own: no Tried list names it, while every
    # Accepted and every retry's removed direction is one the stage tried (ADR-0124).
    rows = [stage for stage in report['stages'] if stage['status'] != 'skipped']
    rows.append(report['one_fit'])
    for row in rows:
        assert 'structure.atom_sites[Ba].adp_iso' not in row['tried'], row['name']
        assert set(row['accepted']) <= set(row['tried']), row['name']
        assert set(row.get('retry_removed') or []) <= set(row['tried']), row['name']
    adp = next(stage for stage in report['stages'] if stage['name'] == 'adp')
    assert 'structure.atom_sites[La].adp_iso' in adp['tried']
    assert 'structure.atom_sites[La].adp_iso' in report['one_fit']['tried']


def test_a_one_fit_with_nothing_else_to_try_ends_on_its_undo(tmp_path):
    # The profile stage holds Lorentz X below zero; the one fit then frees only Y, as the
    # kept result does, so a refit would repeat the kept fit and the run ends on the Undo.
    case = 'pd-neut-cwl_cosio-d20'
    target = tmp_path / case
    shutil.copytree(EXAMPLES / case / 'project', target)
    project = edi.Project.load(str(target))
    for parameter in project.free_parameters:
        parameter.free = False
    for parameter in project.parameters:
        if parameter.name in {'broad_lorentz_x', 'broad_lorentz_y'}:
            parameter.free = True
    report = project.fit_sequence()

    assert report['status'] == 'completed'
    assert report['one_fit']['status'] == 'rejected'
    refit = report['terminal_trials'][-1]
    assert (refit['name'], refit['status'], refit['reason']) == (
        'refit',
        'skipped',
        'same_selection',
    )
    assert not any(fit['stage'] == 'refit' for fit in report['fits'])
    # The last accepted result stands: the plateau's.
    plateau = next(row for row in report['terminal_trials'] if row['name'] == 'plateau')
    assert plateau['status'] == 'accepted'
    assert report['reduced_chi_square'] == plateau['chi_square_after']


def test_a_last_trial_that_leaves_a_kept_term_undetermined_holds_that_term(tmp_path):
    # Tried again at the end, the rise rate leaves the offset that an earlier stage kept
    # undetermined. The offset is held and the rest fitted. That is better, so the rise rate stays.
    copied = tmp_path / 'project'
    shutil.copytree(EXAMPLES / 'pd-neut-tof_diamond-dream_basic' / 'project', copied)
    project = edi.Project.load(str(copied))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()

    assert report['status'] == 'completed', 'The sequence runs to its end'
    offset = 'experiment.instrument.calib_d_to_tof_offset'
    rise = 'experiment.instrument_profile.rise_alpha_0'
    trial = next(row for row in report['terminal_trials'] if row['tried'] == [rise])
    assert trial['status'] == 'accepted', 'The last trial is kept'
    assert trial['reason'] == f'undetermined:{offset}', 'The trial names the term it holds'
    fitted = {row['path'] for row in report['parameters']}
    assert rise in fitted and offset not in fitted, 'The rise rate is fitted, the offset is not'
    held = {row['path']: row['rule'] for row in report['held']}
    assert held[offset] == 'undetermined', 'The report says why the offset is held'
    # FullProf fits the same 1948 points with 15 parameters and prints 18.1 (PROVENANCE.md of the
    # example).
    assert (report['n_points'], len(fitted)) == (1948, 15), (
        'The fit has as many points and parameters as that of FullProf'
    )
    assert report['reduced_chi_square'] == pytest.approx(18.1, rel=0.01), (
        "The fit ends within one percent of FullProf's reduced chi-square"
    )


def test_a_dataset_that_pays_for_the_others_is_named_and_the_result_stands(tmp_path):
    # PbSO4 fitted with more weight on the neutron pattern, then with even weights. The laboratory
    # pattern gains more than the neutron pattern loses.
    copied = tmp_path / 'project'
    shutil.copytree(EXAMPLES / 'pd-neut-xray-cwl_pbso4-d1a-lab' / 'project', copied)
    project = edi.Project.load(str(copied))
    neutron, laboratory = project.experiments
    neutron.dataset_weight, laboratory.dataset_weight = 0.6, 0.4
    begun = {bank.name: bank.chi_square for bank in plain_fit(project, copied).banks}
    neutron.dataset_weight = laboratory.dataset_weight = 0.5
    report = project.fit_sequence()

    assert report['status'] == 'completed' and not report['project_restored'], (
        'Patterns fitted together are judged by their sum, so the result stands'
    )
    ended = {bank['name']: bank['chi_square'] for bank in report['banks']}
    assert ended['d1a'] > 1.02 * begun['d1a'], (
        'The neutron pattern ends more than 2 percent above the plain fit'
    )
    assert sum(ended.values()) < sum(begun.values()), 'The two patterns together end lower'
    rise = report['rise']
    assert rise['dataset'] == 'd1a', 'The report names the pattern that ended higher'
    assert rise['weighted_sum_of_squares_start'] == pytest.approx(begun['d1a'], rel=1e-6), (
        'Its start is the sum the plain fit gave this pattern'
    )
    assert rise['weighted_sum_of_squares'] == pytest.approx(ended['d1a'], rel=1e-9), (
        'Its end is the sum of this pattern in the kept result'
    )


def test_a_first_stage_that_ends_higher_is_undone_and_the_later_ones_run(tmp_path):
    # With nothing selected, the fit of the scale and the cell ends a little above its start. That
    # stage always runs; it is not one that is only tried.
    case = 'pd-neut-cwl_ceb6-d20'
    copied = tmp_path / case
    shutil.copytree(EXAMPLES / case / 'project', copied)
    project = edi.Project.load(str(copied))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()

    first = report['stages'][0]
    assert (first['name'], first['status']) == ('scale', 'undone'), 'The first stage is undone'
    assert first['reason'].startswith('objective_rose'), 'Its row says that the sum rose'
    later = {row['name'] for row in report['stages'][1:] if row['status'] == 'accepted'}
    assert 'profile' in later, 'A later stage is fitted and kept'
    assert report['status'] == 'completed', 'The run gives a result'
    assert not report['project_restored'], 'The project has that result'
    # Release 26.20 ended at 3.97.
    assert report['reduced_chi_square'] < 3.97, 'The fit ends no higher than in an earlier release'
