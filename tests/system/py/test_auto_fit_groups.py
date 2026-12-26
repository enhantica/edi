# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit frees whole groups of parameters in the order of its workflow (ADR-0171).

First the profile, then the structure with the profile held, then everything together, then the
effects the sample may have. Neutron powder patterns at constant wavelength and by time of flight.
The truth, the best fit of any set of parameters and every sum of squares come from textbook
formulas (tests/fixtures/auto_fit_groups).
"""

import itertools
import json
import math
import re
import shutil
from dataclasses import replace

import edi
import pytest

from tests.fixtures.assistant_sequence.after_first_fit import check_what_follows
from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files
from tests.fixtures.auto_fit_groups import mixing, projects, pulsed
from tests.fixtures.auto_fit_groups.projects import (
    CASES,
    PATHS,
    ROOT,
    TENSOR,
    TERMS,
    WIDTHS,
    project_files,
)
from tests.fixtures.auto_fit_negative.projects import CASES as NEGATIVE

ABSORBED = NEGATIVE['angle-corrected']
POOR = ['cell-0.05', 'cell-0.1', 'cell-0.2', 'narrow', 'wide', 'all-poor']
# What each group frees in these projects, written by hand from the workflow.
CELL = {'scale', 'a', 'c', 'zero', 'level', 'slope', 'u', 'v', 'w'}
GROUPS = [
    ('profile.cell', CELL),
    ('profile.shape', {'x', 'y'}),
    ('structure.scale', {'scale', 'level', 'slope'}),
    ('structure.coordinates', {'z'}),
    ('structure.displacements', {'adp_iso'}),
    ('everything', set(TERMS)),
]
OWN = [(group, own) for group, own in GROUPS if group != 'structure.scale']
AFTER = {'weak_terms'}
STATUSES = {'accepted', 'reduced', 'undone', 'skipped'}
ONE_PERCENT = 1.01
ENDLESS = 3000  # questions whether to stop; the longest run of these patterns asks 200 times
AS_GOOD = 4  # the largest F for which a term may be held


def load(folder, name, ticked=()):
    write_files(folder / name, project_files(name))
    project = edi.Project.load(str(folder / name))
    for term in ticked:
        parameter_of(project, term).free = True
    assert len(project.free_parameters) == len(ticked), 'Only the ticked terms are free'
    return project


def parameter_of(project, term, place=0):
    phase = ('fe', 'other')[place]
    bank, structure = project.experiments[place], project.structures[phase]
    if term == 'scale':
        return bank.linked_structures[phase].scale
    if term in {'a', 'c'}:
        return getattr(structure.cell, f'length_{term}')
    if term in {'z', 'adp_iso'}:
        return getattr(structure.atom_sites['Fe'], {'z': 'fract_z'}.get(term, term))
    if term in TENSOR:
        return getattr(structure.atom_site_aniso['Fe'], TENSOR[term].rpartition('.')[2])
    if term in {'level', 'slope'}:
        return bank.background_terms[('level', 'slope').index(term)].coef
    owner = bank.instrument if term == 'zero' else bank.instrument_profile
    return getattr(owner, PATHS[term].rpartition('.')[2])


def sum_of(project, name):
    """Return the sum of squares at the project's values, from the formulas alone."""
    values = {term: parameter_of(project, term).value for term in CASES[name].terms}
    if 'other' in CASES[name].start:
        values['other'] = project.experiments[0].linked_structures['other'].scale.value
        values['other_a'] = project.structures['other'].cell.length_a.value
    turned = project.experiments[0].preferred_orientation
    if turned:
        assert [(row.index_h, row.index_k, row.index_l) for row in turned] == [(0, 0, 1)], (
            'The plates lie on 0 0 1'
        )
        values['r'] = turned[0].march_r.value
    return CASES[name].sum_at(**values)


def terms(paths):
    """Return the short names of the terms at these paths of a report."""
    names = {path: term for term, path in (PATHS | TENSOR).items()}
    return {names.get(path, path) for path in paths}


def rows_of(report, name):
    return [row for row in report['stages'] if row['name'] == name]


@pytest.mark.parametrize('name', ['near', 'far'])
def test_the_groups_run_in_the_order_of_the_workflow(tmp_path, name):
    report = load(tmp_path, name).fit_sequence()
    order = []
    for row in report['stages']:
        # Weak terms may be looked at after any part.
        if row['status'] != 'skipped' and row['name'] not in {*order, *AFTER}:
            order.append(row['name'])
    groups = [group for group, _ in GROUPS]
    assert order[: len(groups)] == groups, 'Profile, then structure, then everything together'
    rest = order[len(groups) :]
    assert all(entry.startswith('effect.') for entry in rest), 'After that only effects are tried'
    assert {row['status'] for row in report['stages']} <= STATUSES, 'Each row says how it ended'
    assert 'one_fit' not in report, 'The row of everything takes the place of the one fit'


@pytest.mark.parametrize('name', ['near', 'far'])
@pytest.mark.parametrize(('group', 'own'), OWN, ids=[group for group, _ in OWN])
def test_a_group_frees_its_own_terms(tmp_path, name, group, own):
    report = load(tmp_path, name).fit_sequence()
    rows = rows_of(report, group)
    if group == 'everything':
        # A weak term may join only after the others.
        rows += [
            row
            for row in report['stages'][report['stages'].index(rows[0]) :]
            if row['name'] in AFTER
        ]
    freed = set().union(*(terms(row['tried']) for row in rows))
    if group == 'profile.shape':
        freed -= {'scale'}  # may follow, since the structure gives the intensities
    assert freed == own, 'The group frees the terms the workflow gives it and no other'


@pytest.mark.parametrize('name', ['near', 'far'])
def test_the_profile_takes_its_intensities_from_the_structure(tmp_path, name):
    stages = load(tmp_path, name).fit_sequence()['stages']
    profile = [
        row for row in stages if row['name'].startswith('profile.') and row['status'] != 'skipped'
    ]
    assert profile and profile[0]['intensities'] == 'structure', (
        'The structure gives the intensities, however far it is'
    )
    free = [row for row in profile if row['intensities'] == 'free']
    assert len(free) + sum(row['intensities'] == 'structure' for row in profile) == len(profile), (
        'Each row says where its intensities come from'
    )
    assert all(row['reason'] == 'structure_failed' for row in free), (
        'They are free only after the way with the structure failed'
    )


@pytest.mark.parametrize('name', ['near', 'far', *POOR])
def test_a_poor_start_ends_where_the_best_fit_is(tmp_path, name):
    project = load(tmp_path, name)
    report = project.fit_sequence()
    values, uncertainties, total = CASES[name].best()
    assert report['status'] == 'completed', 'The run ends with a result'
    assert sum_of(project, name) <= ONE_PERCENT * total, (
        'The end is within one percent of the best fit of all terms'
    )
    for term in ('a', 'c', 'z', 'adp_iso'):
        distance = abs(parameter_of(project, term).value - values[term])
        assert distance <= 3 * uncertainties[term], f'{term} is that of the best fit'


# The rough surface has its own case: the formula here is one of the two edi may choose.
@pytest.mark.parametrize('name', [name for name in CASES if name != 'rough'])
def test_no_run_ends_above_its_start(tmp_path, name):
    project = load(tmp_path, name)
    start = sum_of(project, name)
    report = project.fit_sequence()
    assert report['status'] in {'completed', 'not_physical'}, 'The run ends with a result'
    assert sum_of(project, name) < start, 'The project ends below its start'


@pytest.mark.parametrize('name', ['near', 'far', 'all-poor'])
def test_everything_together_is_no_worse_than_the_groups_before(tmp_path, name):
    stages = load(tmp_path, name).fit_sequence()['stages']
    together = [row for row in stages if row['name'] == 'everything']
    assert together, 'Everything is fitted together'
    last = together[0]
    points = len(CASES[name].angles)
    before = [
        row['chi_square_after'] * (points - len(row['tried']))
        for row in stages[: stages.index(last)]
        if row['status'] in {'accepted', 'reduced'} and row.get('intensities') != 'free'
    ]
    assert before, 'Groups were fitted before'
    assert last['chi_square_after'] * (points - len(last['tried'])) <= 1.0001 * min(before), (
        'Its sum of squares is as low as that of the best group'
    )


def test_a_displacement_below_zero_does_not_cost_the_widths(tmp_path):
    case = CASES['tensor']
    values, uncertainties, _ = case.best()
    assert values['b33'] < -3 * uncertainties['b33'], 'The best fit of everything is no tensor'
    assert values['x'] > 3 * uncertainties['x'], 'The Lorentzian part is clear'
    project = load(tmp_path, 'tensor')
    report = project.fit_sequence()
    ended = {term: parameter_of(project, term).value for term in TENSOR}
    # The best fit of the other terms, with the displacements the project ends with.
    _, _, least = case.best(**ended)
    kept = len(case.terms) - len(ended)
    for row in report['held']:
        (term,) = terms([row['path']])
        if term in WIDTHS:
            _, _, without = case.best(**ended | {term: row['value']})
            cost = (without - least) / (least / (len(case.angles) - kept))
            assert cost <= AS_GOOD, f'{term} is held only where that costs little'
    fitted = terms(row['path'] for row in report['parameters'])
    held = terms(row['path'] for row in report['held'])
    assert set(WIDTHS) <= fitted | held, 'Each width is fitted, or held and named'
    profile = [
        row['chi_square_after']
        for row in report['stages']
        if row['name'].startswith('profile.')
        and row['status'] in {'accepted', 'reduced'}
        and row.get('intensities') == 'structure'
    ]
    assert profile and report['reduced_chi_square'] <= 1.001 * min(profile), (
        'The end is no worse than the profile part'
    )
    assert sum_of(project, 'tensor') <= ONE_PERCENT * least, (
        'The end is within one percent of the best fit with these displacements'
    )


@pytest.mark.parametrize('name', ['near', 'tensor', 'one-peak', 'wrong'])
def test_a_run_never_repeats_a_fit_and_ends_by_itself(tmp_path, name):
    asked = []

    def stop():
        asked.append(1)
        return len(asked) > ENDLESS

    report = load(tmp_path, name).fit_sequence(should_cancel=stop)
    assert report['status'] != 'cancelled', 'The run ends by itself'
    groups = {}
    for fit in report['fits']:
        groups.setdefault(fit['stage_index'], []).append(fit)
    for index, fits in groups.items():
        seen = [(tuple(sorted(fit['held'])), fit['chi_square'], fit['iterations']) for fit in fits]
        assert len(seen) == len(set(seen)), 'No fit runs twice with the same terms held'
        # Each new fit of a group holds a term more, or gives one back.
        most = 2 * (len(report['stages'][index]['tried']) + 1)
        assert len(fits) <= most, 'The number of fits of a group is limited by its terms'


@pytest.mark.parametrize('name', ['wrong-atoms', 'wrong'])
def test_a_structure_far_wrong_ends_by_itself_and_stop_gives_it_back(tmp_path, name):
    project = load(tmp_path / 'whole', name)
    start = sum_of(project, name)
    seen, asked = [], []

    def stop():
        asked.append(1)
        return len(asked) > ENDLESS

    report = project.fit_sequence(on_iteration=seen.append, should_cancel=stop)
    assert report['status'] in {'completed', 'not_physical'}, 'The run ends by itself'
    assert sum_of(project, name) < start, 'The project ends below its start'
    counted = sum(fit['iterations'] for fit in report['fits'])
    assert len(seen) == counted > 0, 'Every iteration of every fit is shown'

    for part in (4, 2):
        project = load(tmp_path / f'stopped-{part}', name)
        values = [(p.value, p.uncertainty, p.free) for p in project.parameters]
        seen.clear()
        report = project.fit_sequence(
            on_iteration=seen.append, should_cancel=lambda limit=counted // part: len(seen) > limit
        )
        assert report['status'] == 'cancelled' and report['project_restored'], 'It ends as stopped'
        assert [(p.value, p.uncertainty, p.free) for p in project.parameters] == values, (
            'Values, uncertainties and free marks are as before'
        )


def test_one_peak_gives_what_it_can(tmp_path):
    # It cannot give two cell lengths and an offset, or three Gaussian widths.
    project = load(tmp_path, 'one-peak')
    report = project.fit_sequence()
    # What the peak gives beyond doubt: its place, its width and its area.
    least = CASES['one-peak'].best(('scale', 'zero', 'w', 'level'))[2]
    assert report['status'] == 'completed', 'The run goes on to its end'
    assert sum_of(project, 'one-peak') <= ONE_PERCENT * least, (
        'The end is as good as a fit of what one peak gives'
    )


def test_ticked_terms_are_fitted_alone(tmp_path):
    ticked = ('scale', 'z', 'adp_iso')
    project = load(tmp_path, 'oriented', ticked)
    others = {term: parameter_of(project, term).value for term in TERMS if term not in ticked}
    report = project.fit_sequence()
    check_what_follows(report)
    assert terms(row for stage in report['stages'] for row in stage['tried']) <= set(ticked), (
        'Only the ticked terms are fitted'
    )
    assert {term: parameter_of(project, term).value for term in others} == others, (
        'The other terms keep their values'
    )
    assert not project.experiments[0].preferred_orientation, 'No effect is added'


@pytest.mark.parametrize('name', ['near', 'far', 'oriented'])
def test_absorption_is_not_tried_at_constant_wavelength(tmp_path, name):
    # Hewat's factor is exp(a + b sin^2(theta)): a change of the scale and of every B.
    report = load(tmp_path, name).fit_sequence()
    assert rows_of(report, 'everything'), 'The groups are fitted'
    assert not rows_of(report, 'effect.absorption'), 'The data cannot tell absorption from B'


def absorbed(folder, ticked):
    write_files(folder / 'absorbed', project_files('absorbed'))
    project = edi.Project.load(str(folder / 'absorbed'))
    displacement = project.structures['fe'].atom_sites['Fe'].adp_iso
    displacement.value = ABSORBED.truth['adp_iso']
    bank = project.experiments[0]
    own = {
        'scale': bank.linked_structures['fe'].scale,
        'loss': bank.absorption.mu_r,
        'adp_iso': displacement,
    }
    own['loss'].value = 0.8 * ABSORBED.truth['loss']
    for parameter in project.free_parameters:
        parameter.free = False
    for term in ticked:
        own[term].free = True
    return project, own


def test_a_ticked_absorption_is_fitted_at_constant_wavelength(tmp_path):
    # With B fixed the pattern tells the absorption.
    project, own = absorbed(tmp_path, ('scale', 'loss'))
    fixed = replace(ABSORBED, free=('scale', 'loss'))
    values, uncertainties, total = fixed.best(adp_iso=ABSORBED.truth['adp_iso'])
    assert values['loss'] > 3 * uncertainties['loss'], 'The absorption is well determined'
    report = project.fit_sequence()
    assert report['status'] == 'completed' and not report['held'], 'Both ticked terms are fitted'
    assert {row['path'] for row in report['parameters']} == {
        'experiment.linked_structures[fe].scale',
        'experiment.absorption.mu_r',
    }, 'Nothing else is fitted'
    assert report['weighted_sum_of_squares'] == pytest.approx(total, rel=1e-5), (
        'The end is the best fit of the two'
    )
    for term in ('scale', 'loss'):
        assert abs(own[term].value - values[term]) < 0.05 * uncertainties[term], (
            f'{term} is that of the best fit'
        )


def test_a_near_start_takes_no_group(tmp_path):
    case = CASES['close']
    total = case.best()[2]
    assert total < case.sum_at() < 2 * total, 'The start is within a factor of two of the best'
    project = load(tmp_path, 'close', TERMS)
    report = project.fit_sequence()
    check_what_follows(report)
    assert 'weak_terms' not in {row['name'] for row in report['stages']}, 'No term is in question'
    assert len(report['fits']) == 3, 'One fit, and the second way with its fit of the scale'
    assert sum_of(project, 'close') <= ONE_PERCENT * total, 'It ends at the best fit'


@pytest.mark.parametrize('name', ['near-neutral', 'oriented-neutral'])
def test_an_effect_at_the_value_that_changes_nothing_is_not_on(tmp_path, name):
    project = load(tmp_path, name)
    report = project.fit_sequence()
    tried = {path for row in report['stages'] for path in row['tried']}
    assert tried and terms(tried) <= set(TERMS), 'The groups leave the effects alone'
    found = project.experiments[0].preferred_orientation[0].march_r
    assert found.value == 1 and not found.free, 'It keeps the value that changes nothing'


def test_plates_that_lie_flat_are_only_named_as_a_hint(tmp_path):
    # An axis without a meaning can lower the sum as much, so the user has to know the sample.
    project = load(tmp_path, 'oriented')
    report = project.fit_sequence()
    rows = rows_of(report, 'effect.preferred_orientation')
    assert rows and all(row['status'] == 'undone' for row in rows), (
        'The effect is tried and taken off again'
    )
    assert not project.experiments[0].preferred_orientation, 'Nothing is added to the project'
    assert not [row for row in report['parameters'] if 'orientation' in row['path']], (
        'The result has no term of it'
    )
    (hint,) = [text for text in report['hints'] if 'preferred orientation' in text.casefold()]
    assert 'improves' in hint and 'check whether your sample' in hint, (
        'The report says what it would give and what the user has to check'
    )


def test_ticked_plates_that_lie_flat_are_fitted(tmp_path):
    project = load(tmp_path, 'oriented-neutral', TERMS)
    (row,) = project.experiments[0].preferred_orientation
    row.march_r.free = True
    report = project.fit_sequence()
    assert report['status'] == 'completed' and row.march_r.free, 'What the user ticks is fitted'
    truth = CASES['oriented'].truth['r']
    assert abs(row.march_r.value - truth) < 3 * row.march_r.uncertainty, (
        'It is that of the pattern'
    )
    assert sum_of(project, 'oriented-neutral') < ONE_PERCENT * CASES['oriented'].best()[2], (
        'The end is the best fit'
    )


def project_has_effect(report):
    return any(
        part in row['path']
        for row in report['parameters']
        for part in ('orientation', 'absorption', 'displacement', 'transparency')
    )


@pytest.mark.parametrize('name', ['near', 'smooth'])
def test_displacement_and_transparency_are_not_tried(tmp_path, name):
    report = load(tmp_path, name).fit_sequence()
    # Preferred orientation is tried on a powder, and this pattern has none.
    effects = [row for row in report['stages'] if row['name'].startswith('effect.')]
    assert {row['name'] for row in effects} <= {'effect.preferred_orientation'}, (
        'Neither displacement nor transparency is tried'
    )
    assert all(row['status'] == 'undone' for row in effects), 'What is tried is taken off again'
    fitted = {path for row in report['stages'] if row not in effects for path in row['tried']}
    assert fitted and terms(fitted) <= set(TERMS), 'No group fits a term of an effect'
    assert not project_has_effect(report), 'The end has no effect'


@pytest.mark.parametrize('name', ['wrong-atoms', 'wrong-narrow', 'wrong-broad'])
def test_a_coordinate_ends_on_a_position_that_can_be_used_or_is_held(tmp_path, name):
    # At z = 0.25 the pattern does not change with z at first, so a step can be of any length.
    project = load(tmp_path, name)
    report = project.fit_sequence()
    z = parameter_of(project, 'z')
    if z.free:
        assert z.uncertainty and z.uncertainty <= 0.1, 'The pattern tells where the atom is'
        assert math.ulp(z.value) < z.uncertainty / 10, (
            'So far from the cell a number has no digits left for the place in it'
        )
    else:
        assert z.value in {row['value'] for row in report['held'] if row['path'] == PATHS['z']}, (
            'A coordinate that is held is named with its value'
        )
    values, uncertainties, least = CASES[name].best()
    if z.free and sum_of(project, name) <= ONE_PERCENT * least:
        # The same place in another cell is as good, and so is its image in the mirror at z = 0.
        place = abs(z.value - round(z.value))
        assert abs(place - abs(values['z'])) <= 3 * uncertainties['z'], 'It is the right place'


def test_what_stays_held_leads_to_one_more_fit_from_the_start(tmp_path):
    # With the cell 5 % off the groups end with terms held that a fit of all may free.
    project = load(tmp_path, 'again')
    start = sum_of(project, 'again')
    report = project.fit_sequence()
    # A fit that is lower already when its iterations end goes on in one more row.
    *stopped, row = [row for row in rows_of(report, 'everything') if row.get('part')]
    assert all(one['status'] == 'undone' for one in stopped), 'One of the rows is the result'
    assert row['part'] == 2 and terms(row['tried']) == set(TERMS), 'Everything is fitted together'
    points = start / row['chi_square_before']
    assert points == pytest.approx(len(project.experiments[0].data.two_theta), rel=0.05), (
        'The fit begins at the values of the project, not at the end of the groups'
    )
    end = report['reduced_chi_square']
    # The rows of an end that a lower one took the place of say so.
    others = [
        stage['chi_square_after'] for stage in report['stages'] if stage['reason'] == 'higher_end'
    ]
    assert row['status'] in {'accepted', 'reduced'}, 'This start is helped by it'
    assert end == pytest.approx(row['chi_square_after'], rel=1e-6), 'The lower end stays'
    assert end < others[-1], 'It is kept because it is lower than the end of the groups'
    assert sum_of(project, 'again') <= ONE_PERCENT * CASES['again'].best()[2], 'It is the best fit'
    assert len(report['fits']) <= 60, 'A run has at most 60 fits'


def test_a_lower_end_with_an_impossible_mixing_is_not_kept_below_twice(tmp_path):
    # Much noise brings the two ends so close that the possible peak shape stays.
    widths = {name: 0.25 * projects.TRUTH[name] for name in 'uvw'}
    files = mixing.project_files(1.45, noise=10, truth={'adp_iso': 2.0}, start=widths)
    write_files(tmp_path / 'project', files)
    report = edi.Project.load(str(tmp_path / 'project')).fit_sequence()
    end = report['reduced_chi_square']
    # The last row of the fit from the start gives its end.
    row = [row for row in rows_of(report, 'everything') if row.get('part')][-1]
    assert 1.01 < end / row['chi_square_after'] < 2, 'The other end is lower, but not twice'
    assert (row['status'], row['reason']) == ('undone', 'mixing_outside'), 'It is not kept'
    assert (report['status'], report['reason']) == ('completed', 'everything'), (
        'The run gives the possible peak shape'
    )
    assert not report['warnings'], 'Nothing in the result is impossible'
    (hint,) = [text for text in report['hints'] if 'lower end' in text]
    told = [float(number) for number in re.findall(r'\d+\.\d+', hint)]
    assert told == [pytest.approx(row['chi_square_after'], abs=0.01)], (
        'The user is told how low the refused end was'
    )
    assert 'peak shape is not physical' in hint, 'And that its peak shape is the reason'


def test_a_lower_end_that_is_not_kept_is_told(tmp_path):
    project = load(tmp_path, 'lower-refused', TERMS)
    report = project.fit_sequence()
    end = report['reduced_chi_square']
    second = [
        index
        for index, row in enumerate(report['stages'])
        if row.get('part') == 2 and row['status'] == 'undone'
    ]
    # Where the refused fit ended: on the way there it was lower still, with more terms free.
    ends = [report['stages'][index]['chi_square_after'] for index in second]
    lower = [value for value in ends if value and value < 0.99 * end]
    assert lower, 'The second attempt was more than 1 % lower'
    (hint,) = [text for text in report['hints'] if 'lower end' in text]
    told = [float(number) for number in re.findall(r'\d+\.\d+', hint)]
    assert told == [pytest.approx(min(lower), abs=0.01)], 'The user is told how low it was'
    assert hint.partition('not kept: ')[2], 'And why it is not the result'
    assert not [text for text in report['hints'] if 'the lower one is kept' in text], (
        'Nothing says that the lower one was kept'
    )


def write_datasets(folder, names, mode):
    """Write one project with a dataset and a structure for each of the named cases."""
    files = {path: raw.decode() for path, raw in project_files(names[0]).items()}
    files = {path: text for path, text in files.items() if not path.startswith(('exp', 'str'))}
    files['analysis/analysis.edi'] = files['analysis/analysis.edi'].replace(
        '_fitting_mode.type single', f'_fitting_mode.type {mode}'
    )
    for number, name in enumerate(names):
        one = {path: raw.decode() for path, raw in project_files(name).items()}
        files[f'experiments/bank{number}.edi'] = (
            one['experiments/bank.edi']
            .replace('data_bank', f'data_bank{number}', 1)
            .replace('\nfe ', f'\nfe{number} ', 1)
        )
        files[f'structures/fe{number}.edi'] = one['structures/fe.edi'].replace(
            'data_fe', f'data_fe{number}', 1
        )
    write_files(folder, {path: text.encode() for path, text in files.items()})
    return edi.Project.load(str(folder))


def test_a_run_that_reaches_its_last_fit_too_early_says_what_is_left(tmp_path):
    # Five datasets with poor starts, each fitted by itself, need more fits than one run makes.
    names = ('again', 'again-in-vain', 'broad', 'again', 'wrong-broad')
    project = write_datasets(tmp_path / 'project', names, 'independent')
    report = project.fit_sequence()
    assert len(report['fits']) <= 60, 'A run has at most 60 fits'
    assert not rows_of(report, 'everything'), 'It ends before everything is fitted together'
    assert report['status'] == 'handed_back', 'A run that did not finish is no completed one'
    plan = {
        path
        .replace('experiment.', f'experiments[bank{number}].')
        .replace('structure.', f'structures[fe{number}].')
        .replace('[fe].', f'[fe{number}].')
        for number in range(len(names))
        for path in PATHS.values()
    }
    tried = {path for row in report['stages'] for path in row['tried']}
    held = {row['path'] for row in report['held']}
    left = plan - tried
    assert left and left <= held, 'Each term it did not reach is named'


def test_the_fit_from_the_start_leaves_no_term_of_the_plan_out(tmp_path):
    # The first end does not see the second phase; the fit from the start replaces that end.
    project = load(tmp_path, 'again-absent-phase')
    report = project.fit_sequence()
    (row,) = [row for row in rows_of(report, 'everything') if row.get('part')]
    assert row['status'] in {'accepted', 'reduced'}, 'The fit from the start is the lower end'
    plan = {*PATHS.values()}
    plan = {path.replace('structure.', 'structures[fe].') for path in plan} | {
        'experiment.linked_structures[other].scale',
        'structures[other].cell.length_a',
    }
    named = {row['path'] for row in report['parameters'] + report['held']}
    assert plan <= named, 'Each term is fitted or named as held'


def test_a_roughness_the_pattern_hardly_shows_is_not_kept(tmp_path):
    project = load(tmp_path, 'hardly-rough')
    report = project.fit_sequence()
    kept = [
        parameter
        for parameter in project.parameters
        if parameter.name.rpartition('.')[2].startswith(('pitschke_', 'suortti_'))
        and parameter.free
    ]
    # The s.u. grow by what neighbouring points have in common, never shrink.
    assert not kept or any(abs(one.value) >= 3 * one.uncertainty for one in kept), (
        'A roughness stays only with a term at least 3 s.u. from 0'
    )
    assert report['status'] in {'completed', 'not_physical'}, 'The run gives a result'


def test_a_term_without_a_neutral_value_is_held_at_that_of_the_project(tmp_path):
    # With the first term at 1 the surface is smooth, whatever the second one is.
    project = load(tmp_path, 'smooth', TERMS)
    experiment = project.experiments[0]
    experiment.surface_roughness_type = 'suortti'
    roughness = experiment.surface_roughness
    roughness.suortti_a.value, roughness.suortti_b.value = 1.0, 0.37
    roughness.suortti_b.free = True
    report = project.fit_sequence()
    held = {row['path']: row for row in report['held']}
    row = held['experiment.surface_roughness.suortti_b']
    assert (row['rule'], row['value']) == ('undetermined', 0.37), 'It is named with its value'
    assert (roughness.suortti_b.value, roughness.suortti_b.free) == (0.37, False), (
        'The project keeps its own value, a zero would mean something else'
    )


def test_a_far_lower_end_is_kept_although_its_mixing_is_impossible(tmp_path):
    # The other end has a possible mixing and more than four times the chi-square: a wrong minimum.
    write_files(tmp_path / 'project', mixing.project_files())
    project = edi.Project.load(str(tmp_path / 'project'))
    for term in TERMS:
        if term not in {'x', 'y'}:
            parameter_of(project, term).free = True
    share = project.experiments[0].peak_profile.mixing_eta_0
    share.free = True
    report = project.fit_sequence()
    (second,) = [row for row in rows_of(report, 'first_fit') if row.get('part')]
    assert second['status'] in {'accepted', 'reduced'}, 'The far lower end is kept'
    # The pattern is one sigma off at each point, so the true model has a chi-square near one.
    assert report['reduced_chi_square'] < 1.05, 'It is the best fit'
    assert share.free and share.value > 1, 'Its mixing is that of the pattern'
    assert (report['status'], report['reason']) == ('not_physical', 'mixing_outside'), (
        'The report judges the end that is kept'
    )
    assert [row['kind'] for row in report['warnings']] == ['mixing_outside'], (
        'The user is warned about the peak shape'
    )


@pytest.mark.parametrize(('name', 'ticked'), [('near', TERMS), ('near', ()), ('all-poor', TERMS)])
def test_a_second_press_does_not_speak_of_a_stopped_attempt(tmp_path, name, ticked):
    project = load(tmp_path, name, ticked)
    first = project.fit_sequence()
    again = project.fit_sequence()
    assert (first['status'], again['status']) == ('completed', 'completed'), 'Both are results'
    assert not [text for text in again.get('hints', []) if 'stopped' in text], (
        'Nothing was cut short for the user to know of'
    )
    assert again['weighted_sum_of_squares'] <= first['weighted_sum_of_squares'] * (1 + 1e-6), (
        'A fitted project does not get worse'
    )


def test_each_independent_dataset_keeps_the_lower_of_its_two_ends(tmp_path):
    # The first dataset starts with very broad peaks and a wrong cell, the second close to its end.
    files = {path: raw.decode() for path, raw in project_files('broad').items()}
    close = {path: raw.decode() for path, raw in project_files('close').items()}
    files['experiments/second.edi'] = (
        close['experiments/bank.edi']
        .replace('data_bank', 'data_second', 1)
        .replace('\nfe ', '\nother ', 1)
    )
    files['structures/other.edi'] = close['structures/fe.edi'].replace('data_fe', 'data_other', 1)
    files['analysis/analysis.edi'] = files['analysis/analysis.edi'].replace(
        '_fitting_mode.type single', '_fitting_mode.type independent'
    )
    write_files(tmp_path / 'both', {path: text.encode() for path, text in files.items()})
    project = edi.Project.load(str(tmp_path / 'both'))
    for place, term in itertools.product((0, 1), TERMS):
        parameter_of(project, term, place).free = True
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The run gives a result'
    ends = {row['name']: row['chi_square'] for row in report['banks']}
    for name, case in (('bank', 'broad'), ('second', 'close')):
        assert ends[name] <= ONE_PERCENT * CASES[case].best()[2], f'{name} ends at its best fit'


def test_what_the_instrument_gives_is_never_freed(tmp_path):
    report = load(tmp_path, 'near').fit_sequence()
    assert rows_of(report, 'everything'), 'The groups are fitted'
    assert 'wavelength' not in json.dumps([row['tried'] for row in report['stages']]), (
        'The wavelength stays as given'
    )


def test_without_a_structure_only_the_profile_is_fitted(tmp_path):
    write_files(tmp_path / 'no-atoms', project_files('no-atoms'))
    project = edi.Project.load(str(tmp_path / 'no-atoms'))
    report = project.fit_sequence()
    fitted = [row['name'] for row in report['stages'] if row['status'] != 'skipped']
    assert report['status'] == 'completed', 'The run ends with a result'
    assert fitted[:2] == ['profile.cell', 'profile.shape'], 'The profile is fitted by its groups'
    assert all(name.startswith('profile.') or name in {'everything', *AFTER} for name in fitted), (
        'No group of the structure is fitted and no effect is tried'
    )
    tried = terms(path for row in report['stages'] for path in row['tried'])
    assert tried == set(TERMS) - {'scale', 'z', 'adp_iso'}, 'Nothing of a structure is fitted'
    profile = [
        row
        for row in report['stages']
        if row['name'].startswith('profile.') and row['status'] != 'skipped'
    ]
    assert {(row['intensities'], row['reason']) for row in profile} == {
        ('free', 'no_structure')
    }, 'The intensities are free, since no structure gives them'
    values, _, _ = CASES['near'].best()
    for term in ('a', 'c'):
        found = parameter_of(project, term)
        assert abs(found.value - values[term]) <= 3 * found.uncertainty, f'{term} is right'


def _beside_an_instrument_file(folder, *, broadened):
    """Run the measured powder with nothing marked; return the rows of its report."""
    example = ROOT / 'docs/user/cli/pd-xray-cwl_ceo2-round-robin_sample/project'
    shutil.copytree(example, folder / 'sample')
    path = folder / 'sample/experiments/sample.edi'
    if not broadened:
        lines = path.read_text(encoding='utf-8').splitlines(keepends=True)
        start = lines.index('loop_\n', lines.index('_microstructure.strain_model\n') - 4)
        end = next(i for i in range(start, len(lines)) if not lines[i].strip())
        path.write_text(''.join(lines[:start] + lines[end:]), encoding='utf-8')
    project = edi.Project.load(str(folder / 'sample'))
    for parameter in project.free_parameters:
        parameter.free = False
    stages = project.fit_sequence()['stages']
    assert not [
        path for row in stages for path in row['tried'] if '.instrument_profile.' in path
    ], 'No width of the instrument is freed'
    return stages


def test_beside_an_instrument_file_size_and_strain_give_the_widths(tmp_path):
    stages = _beside_an_instrument_file(tmp_path, broadened=True)
    rows = [row for row in stages if row['name'] == 'profile.widths']
    tried = {path for row in rows for path in row['tried']}
    assert tried and all('.microstructure[' in path for path in tried), (
        "The group of the widths fits the sample's own broadening"
    )
    assert not [row for row in stages if row['reason'] == 'widths_from_instrument_file'], (
        'Nothing says that no width is fitted'
    )


def test_an_instrument_file_alone_leaves_no_width_to_fit(tmp_path):
    stages = _beside_an_instrument_file(tmp_path, broadened=False)
    said = [row for row in stages if row['reason'] == 'widths_from_instrument_file']
    assert [(row['name'], row['status'], row['tried']) for row in said] == [
        ('profile.widths', 'skipped', [])
    ], 'One row says that the instrument file gives the widths, and it fits nothing'


def test_the_pulse_of_a_time_of_flight_pattern_is_fitted_after_the_widths(tmp_path):
    write_files(tmp_path / 'pulsed', project_files('pulsed'))
    project = edi.Project.load(str(tmp_path / 'pulsed'))
    report = project.fit_sequence()
    fitted = [row['name'] for row in report['stages'] if row['status'] != 'skipped']
    assert 'profile.pulse' in fitted, 'Without an instrument file rise and decay are fitted'
    assert fitted.index('profile.cell') < fitted.index('profile.pulse'), 'The widths come first'
    assert fitted.index('profile.pulse') < fitted.index('structure.scale'), (
        'The profile is done before the structure'
    )
    freed = {path for row in rows_of(report, 'profile.pulse') for path in row['tried']}
    assert freed == set(pulsed.PULSE.values()), 'The group frees the rise and the decay'
    tried = {path for row in report['stages'] for path in row['tried']}
    assert not tried & pulsed.CALIBRATION, 'The calibration of the instrument stays as given'
    # At the end of the run: each term of the pulse within three uncertainties of the best fit.
    values, uncertainties, _ = pulsed.best()
    profile = project.experiments[0].instrument_profile
    for term, path in pulsed.PULSE.items():
        distance = abs(getattr(profile, path.rpartition('.')[2]).value - values[term])
        assert distance <= 3 * uncertainties[term], f'{term} is that of the best fit'


def pulsed_run(folder, name):
    write_files(folder / name, project_files(name))
    project = edi.Project.load(str(folder / name))
    report = project.fit_sequence()
    rows = rows_of(report, 'effect.absorption')
    assert len(rows) == 1, 'Absorption is always tried by time of flight, once'
    loss = [entry for entry in report['parameters'] if '.absorption.' in entry['path']]
    return project, report, rows[0], loss


def test_absorption_by_time_of_flight_is_found(tmp_path):
    project, report, row, loss = pulsed_run(tmp_path, 'pulsed-absorbed')
    values, uncertainties, total = pulsed.best('pulsed-absorbed')
    assert values['loss'] > 3 * uncertainties['loss'], 'The pattern tells the absorption'
    assert row['status'] == 'accepted' and len(loss) == 1, 'It is tried once and kept'
    assert abs(loss[0]['value'] - values['loss']) <= 3 * uncertainties['loss'], (
        'The absorption is that of the best fit'
    )
    displacement = project.structures['fe'].atom_sites['Fe'].adp_iso.value
    assert abs(displacement - values['adp_iso']) <= 3 * uncertainties['adp_iso'], (
        'B is that of the best fit, no longer lowered by the absorption'
    )
    assert report['weighted_sum_of_squares'] <= ONE_PERCENT * total, 'The end is the best fit'


@pytest.mark.parametrize('name', ['pulsed', 'pulsed-hardly'])
def test_absorption_by_time_of_flight_that_is_not_there_leaves_nothing_behind(tmp_path, name):
    if name == 'pulsed-hardly':
        # Errors of the peak shape look like a loss this small, so it does not count.
        values, uncertainties, _ = pulsed.best(name)
        assert 5 * uncertainties['loss'] < values['loss'] < 0.03, 'It is small and well determined'
    project, _, row, loss = pulsed_run(tmp_path, name)
    assert row['status'] == 'undone' and row['tried'], 'It is tried and taken off again'
    assert not loss, 'The report has no absorption'
    project.save_as(str(tmp_path / 'saved'))
    text = (tmp_path / 'saved/experiments/bank.edi').read_text(encoding='utf-8')
    # A project without absorption says so in one line, with or without a fit.
    said = [line for line in text.splitlines() if line.startswith('_absorption.')]
    assert said == ['_absorption.type none'], 'The saved project has no absorption'


def crystal_run(folder, name):
    shutil.copytree(ROOT / 'docs/user/cli' / name / 'project', folder / name)
    (path,) = (folder / name / 'experiments').glob('*.edi')
    lines = path.read_text(encoding='utf-8').splitlines(keepends=True)
    kept = [line for line in lines if not line.startswith('_extinction.')]
    path.write_text(''.join(kept), encoding='utf-8')
    project = edi.Project.load(str(folder / name))
    for parameter in project.free_parameters:
        parameter.free = False
    assert project.experiments[0].extinction.type == 'none', 'The project says nothing of it'
    report = project.fit_sequence()
    rows = rows_of(report, 'effect.extinction')
    assert len(rows) == 1, 'Extinction of a single crystal is tried once'
    fitted = [entry for entry in report['parameters'] if '.extinction.' in entry['path']]
    return project, rows[0], fitted


def test_extinction_of_a_crystal_that_has_it_is_found(tmp_path):
    # The strongest reflections of this measured crystal are clearly weakened.
    project, row, fitted = crystal_run(tmp_path, 'sc-neut-cwl_tb2ti2o7-heidi')
    assert row['status'] == 'accepted' and row['f_value'] >= AS_GOOD, 'It is tried and kept'
    assert project.experiments[0].extinction.type != 'none', 'The project has it now'
    assert len(fitted) == 1, 'The same in every direction, so one term'
    assert fitted[0]['value'] > 3 * fitted[0]['su'], 'The term is well determined'


def test_extinction_of_a_crystal_without_it_is_taken_off(tmp_path):
    # The published fit of this measured crystal leaves the extinction at zero.
    project, row, fitted = crystal_run(tmp_path, 'sc-neut-cwl_pr2nio4-5c2')
    assert row['status'] == 'undone' and row['tried'], 'It is tried and taken off again'
    assert not fitted and project.experiments[0].extinction.type == 'none', 'Nothing is left'


def _tries_of_the_second_cell(report):
    return [
        row
        for row in report['stages']
        if any('other' in path and 'length_a' in path for path in row['tried'])
    ]


def test_the_cell_of_a_weak_phase_follows_its_scale(tmp_path):
    project = load(tmp_path, 'weak-phase')
    report = project.fit_sequence()
    values, uncertainties, _ = CASES['weak-phase'].best((*TERMS, 'other', 'other_a'))
    assert values['other'] > 3 * uncertainties['other'], 'The pattern shows the phase'
    assert _tries_of_the_second_cell(report), 'A phase that is seen gets its cell fitted'
    distance = abs(project.structures['other'].cell.length_a.value - values['other_a'])
    assert distance <= 3 * uncertainties['other_a'], 'The cell is that of the best fit'


def test_a_phase_that_is_not_there_is_named_and_costs_nothing(tmp_path):
    case = CASES['absent-phase']
    project = load(tmp_path, 'absent-phase')
    start = project.structures['other'].cell.length_a.value
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The run ends with a result'
    assert sum_of(project, 'absent-phase') <= ONE_PERCENT * case.best(other=0.0)[2], (
        'The end is within one percent of the best fit without the phase'
    )
    tries = _tries_of_the_second_cell(report)
    assert [row['status'] for row in tries] in ([], ['undone']), (
        'Nothing in the pattern gives this cell: it is asked once at the most, and not kept'
    )
    assert all(row['name'] == 'weak_terms' for row in tries), 'It is asked at the end only'
    assert project.structures['other'].cell.length_a.value == start, 'The cell stays as given'
    scale = project.experiments[0].linked_structures['other'].scale
    assert (scale.value, scale.free) == (0, False), 'The scale of the phase is held at zero'
    named = {row['path']: row['rule'] for row in report['held'] if '[other]' in row['path']}
    assert set(named.values()) == {'phase_not_seen'} and any('.scale' in path for path in named), (
        'The report names the phase and says that it is not seen'
    )


def test_a_ticked_scale_of_an_absent_phase_is_asked_in_both_attempts(tmp_path):
    case = CASES['absent-phase']
    project = load(tmp_path, 'absent-phase', TERMS)
    project.experiments[0].linked_structures['other'].scale.free = True
    report = project.fit_sequence()
    path = 'experiment.linked_structures[other].scale'
    attempts = [index for index, row in enumerate(report['stages']) if row['name'] == 'first_fit']
    assert len(attempts) == 2, 'The ticked terms are fitted twice, from two starts'
    for index in attempts:
        assert path in report['stages'][index]['tried'], 'The ticked scale belongs to the fit'
        begun = [
            fit for fit in report['fits'] if fit['stage_index'] == index and fit['kind'] == 'first'
        ]
        assert begun and all(path not in fit['held'] for fit in begun), (
            'It is fitted first: only a fit may show that the pattern lacks the phase'
        )
    assert report['status'] == 'completed', 'The run ends with a result'
    assert sum_of(project, 'absent-phase') <= ONE_PERCENT * case.best(other=0.0)[2], (
        'The end is within one percent of the best fit without the phase'
    )


@pytest.mark.parametrize('scale', [0.02, 40.0], ids=['too-low', 'too-high'])
def test_a_weak_phase_is_not_lost_from_a_poor_scale(tmp_path, scale):
    case = CASES['weak-phase']
    values, uncertainties, total = case.best((*TERMS, 'other', 'other_a'))
    project = load(tmp_path, 'weak-phase')
    fitted = project.experiments[0].linked_structures['other'].scale
    fitted.value = scale
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The run ends with a result'
    assert fitted.free and abs(fitted.value - values['other']) <= 3 * uncertainties['other'], (
        'The scale of the weak phase is that of the best fit'
    )
    assert 'phase_not_seen' not in {row['rule'] for row in report['held']}, 'It is seen'
    assert report['weighted_sum_of_squares'] <= ONE_PERCENT * total, (
        'The end is within one percent of the best fit with both phases'
    )


def test_a_rough_surface_is_found_where_it_takes_b_below_zero(tmp_path):
    case = CASES['rough']
    without, uncertainties, total = case.best()
    assert without['adp_iso'] < -3 * uncertainties['adp_iso'], 'Without it B is clearly negative'
    project = load(tmp_path, 'rough')
    report = project.fit_sequence()
    rows = rows_of(report, 'effect.surface_roughness')
    assert rows and rows[-1]['status'] == 'accepted', 'The roughness is tried and kept'
    displacement = parameter_of(project, 'adp_iso')
    assert displacement.value > -2 * displacement.uncertainty, 'B is no longer clearly negative'
    points = len(case.angles)
    assert report['reduced_chi_square'] < total / (points - len(TERMS)), (
        'The end is below the best fit without roughness'
    )
    assert report['status'] == 'completed', 'Nothing unphysical is left'


def test_a_smooth_surface_gets_no_roughness(tmp_path):
    project = load(tmp_path, 'smooth')
    report = project.fit_sequence()
    assert not rows_of(report, 'effect.surface_roughness'), (
        'It is not tried where no B is clearly below zero'
    )
    assert sum_of(project, 'smooth') <= ONE_PERCENT * CASES['smooth'].best()[2], (
        'The end is within one percent of the best fit'
    )
    project.save_as(str(tmp_path / 'saved'))
    text = (tmp_path / 'saved/experiments/bank.edi').read_text(encoding='utf-8')
    assert '_surface_roughness.' not in text, 'The saved project has no roughness'
