"""Check that Auto fit holds a weak term only where the fit stays as good (ADR-0124).

The patterns, their best fits and F come from textbook formulas (tests/fixtures/auto_fit_rule), so
the program under test gives only the values it ends with. F is Hamilton's test: the rise of the
sum of squares over the best fit, for each held term, in units of the reduced chi-square. Below 4
the fit is as good.
"""

import re

import edi
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files
from tests.fixtures.auto_fit_rule.projects import (
    CASES,
    NEEDED,
    PAIRS,
    PATHS,
    SMALL,
    WEAK,
    project_files,
)

NAMES = {path: name for name, path in PATHS.items()}
AS_GOOD = 4


def load(folder, name):
    """Open the case with its free terms marked, as a user would."""
    write_files(folder / name, project_files(name))
    project = edi.Project.load(str(folder / name))
    for parameter in project.free_parameters:
        parameter.free = False
    for term in CASES[name].free:
        parameter_of(project, term).free = True
    return project


def take_back(folder, name):
    """Undo what a fit wrote into the project's folder; the open project keeps its values."""
    files = project_files(name)
    for path in [path for path in (folder / name).rglob('*') if path.is_file()]:
        if path.relative_to(folder / name).as_posix() not in files:
            path.unlink()
    write_files(folder / name, files)


def fit_once(project, folder, name):
    project.analysis.fit(verbosity='off')
    take_back(folder, name)


def parameter_of(project, term):
    bank = project.experiments[0]
    if term == 'scale':
        return bank.linked_structures['fe'].scale
    if term == 'adp_iso':
        return project.structure.atom_sites['Fe'].adp_iso
    return getattr(bank.instrument_profile, PATHS[term].rpartition('.')[2])


def end_of(project, name):
    """Return the sum of squares at the project's values, from the formulas alone."""
    case = CASES[name]
    return case.sum_at(**{term: parameter_of(project, term).value for term in case.free})


def fitted_terms(report):
    return {NAMES[row['path']] for row in report['parameters']}


def cost(project, report, name):
    """Return F of where Auto fit ended against the best fit of every free term."""
    held = len(CASES[name].free) - len(fitted_terms(report))
    return CASES[name].f_at(end_of(project, name), held)


@pytest.mark.parametrize('name', WEAK)
def test_a_term_the_pattern_does_not_need_is_held(tmp_path, name):
    case = CASES[name]
    term = case.weak[0]
    values, uncertainties, _ = case.best()
    without = case.f_at(case.best(**{term: case.start[term]})[2], 1)
    assert abs(values[term]) < 2 * uncertainties[term] and without < AS_GOOD, (
        'The authored term is weak and the fit is as good without it'
    )
    project = load(tmp_path, name)
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'Auto fit runs to its end'
    assert term not in fitted_terms(report), 'A term the pattern does not need is held'
    assert cost(project, report, name) < AS_GOOD, 'The fit without the term is as good'


@pytest.mark.parametrize('name', NEEDED)
def test_a_weak_term_stays_fitted_where_holding_it_makes_the_fit_worse(tmp_path, name):
    case = CASES[name]
    term = case.weak[0]
    values, uncertainties, _ = case.best()
    without = case.f_at(case.best(**{term: case.start[term]})[2], 1)
    assert abs(values[term]) < 2 * uncertainties[term] and without > AS_GOOD, (
        "The authored term is within two uncertainties of zero, and the project's value costs more"
    )
    project = load(tmp_path, name)
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'Auto fit runs to its end'
    assert cost(project, report, name) < AS_GOOD, (
        f'Holding {term} at {parameter_of(project, term).value} made the fit worse'
    )


@pytest.mark.parametrize('name', PAIRS)
def test_two_correlated_terms_are_not_both_given_up(tmp_path, name):
    case = CASES[name]
    values, uncertainties, _ = case.best()
    without = case.f_at(case.best(**dict.fromkeys(case.weak, 0.0))[2], 2)
    assert all(abs(values[term]) < 2 * uncertainties[term] for term in case.weak), (
        'Each of the two is within two uncertainties of zero while the other is free'
    )
    assert without > AS_GOOD, 'Without both the fit is clearly worse'
    project = load(tmp_path, name)
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'Auto fit runs to its end'
    assert set(case.weak) & fitted_terms(report), 'At least one of the two stays fitted'
    assert cost(project, report, name) < AS_GOOD, 'The fit with one of them held is as good'


def test_a_term_whose_zero_would_cost_far_more_stays_where_it_was(tmp_path):
    # From the best fit, holding the negative term at zero costs more than 2 percent.
    name = 'angle-negative'
    case = CASES[name]
    best = case.best()[2]
    assert case.best(x=0.0)[2] > 1.02 * best, 'Zero for the negative term costs over 2 percent'
    project = load(tmp_path, name)
    fit_once(project, tmp_path, name)
    before = {term: parameter_of(project, term).value for term in case.free}
    report = project.fit_sequence()
    after = {term: parameter_of(project, term).value for term in case.free}
    assert after == before and end_of(project, name) <= best * (1 + 1e-6), (
        'The project keeps the better fit it had'
    )
    held = {row['path'] for row in report['held']}
    assert PATHS['x'] in held and 'x' not in fitted_terms(report), (
        'The report names the negative term: it is held where it was'
    )
    assert report['weighted_sum_of_squares'] == pytest.approx(best, rel=1e-6), (
        'Its sum of squares is that of the fit the project had'
    )


def test_a_fit_that_ends_one_percent_higher_says_so(tmp_path):
    name = 'angle-slightly-negative'
    case = CASES[name]
    best = case.best()[2]
    expected = case.best(x=0.0)[2]
    assert 1.01 < expected / best < 1.02, 'Zero for the negative term costs about 1 percent'
    project = load(tmp_path, name)
    fit_once(project, tmp_path, name)
    report = project.fit_sequence()
    assert report['status'] == 'completed' and parameter_of(project, 'x').value == 0, (
        'A Lorentzian term below zero is held at zero'
    )
    rise = report['rise']
    assert rise['weighted_sum_of_squares_start'] == pytest.approx(best, rel=1e-6), (
        'The report names the sum the project had'
    )
    assert rise['weighted_sum_of_squares'] == pytest.approx(expected, rel=1e-6), (
        'The report names the sum it ended with'
    )
    assert [(row['path'], row['value']) for row in rise['held']] == [(PATHS['x'], 0)], (
        'It names the held term as the reason'
    )


REPEATED = [*WEAK, 'crystal-small', *NEEDED, *PAIRS]


@pytest.mark.parametrize('name', REPEATED)
@pytest.mark.parametrize('first', ['plain', 'auto'])
def test_auto_fit_after_a_fit_is_as_good_as_that_fit(tmp_path, first, name):
    case = CASES[name]
    project = load(tmp_path, name)
    if first == 'plain':
        fit_once(project, tmp_path, name)
        fitted = set(case.free)
    else:
        fitted = fitted_terms(project.fit_sequence())
        take_back(tmp_path, name)
    before = end_of(project, name)
    for term in case.free:
        parameter_of(project, term).free = True
    report = project.fit_sequence()
    values, uncertainties, best = case.best()
    fewer = len(fitted - fitted_terms(report))
    points = len(case.observations()[0])
    allowed = AS_GOOD * fewer * best / (points - len(case.free)) + 1e-6 * best
    assert end_of(project, name) <= before + allowed, (
        'The second fit is not worse than the first by more than its held terms may cost'
    )
    clear = {term for term in case.free if abs(values[term]) > 4 * uncertainties[term]}
    assert clear <= fitted_terms(report), (
        'A term clearly above its uncertainty is fitted again, not held'
    )


def told_lines(report, term):
    """Return the lines of the report's text that give the term outside the stages."""
    text = report['table'].partition('\nStep | Status')[0]
    return [line for line in text.splitlines() if PATHS[term] in line]


@pytest.mark.parametrize('name', WEAK)
def test_a_held_term_is_named_with_its_reason(tmp_path, name):
    term = CASES[name].weak[0]
    project = load(tmp_path, name)
    report = project.fit_sequence()
    rows = [row for row in report['held'] if row['path'] == PATHS[term]]
    assert [(row['rule'], row['value']) for row in rows] == [
        ('undetermined', parameter_of(project, term).value)
    ], 'The report names the held term, why and at which value'
    assert any('undetermined' in line for line in told_lines(report, term)), (
        'The text the command line and the app print says the same'
    )


@pytest.mark.parametrize('name', SMALL)
def test_a_displacement_the_pattern_does_not_tell_stays_fitted(tmp_path, name):
    # No model does without a displacement, so it is not a term to hold for being small.
    case = CASES[name]
    values, uncertainties, best = case.best()
    assert 0 < values['adp_iso'] < 2 * uncertainties['adp_iso'], (
        'The displacement is above zero and within two uncertainties of it'
    )
    project = load(tmp_path, name)
    report = project.fit_sequence()
    assert report['status'] == 'completed' and not report['held'], 'Nothing is held'
    assert end_of(project, name) == pytest.approx(best, rel=1e-6), 'It ends at the best fit'
    found = parameter_of(project, 'adp_iso').value
    assert abs(found - values['adp_iso']) < 0.01 * uncertainties['adp_iso'], (
        'The displacement is that of the best fit'
    )
    (row,) = [row for row in report['parameters'] if row['path'] == PATHS['adp_iso']]
    assert row['su'] == pytest.approx(uncertainties['adp_iso'], rel=0.01), (
        'Its uncertainty is that of the best fit and says how little the pattern tells'
    )
    assert report['undetermined'] == [], 'Only moments and modes are named as not determined'


@pytest.mark.parametrize('name', [name for name in NEEDED if name not in SMALL])
def test_a_weak_term_left_fitted_is_named_with_its_reason(tmp_path, name):
    # The last trials free a held term alone, and their row says what that gained.
    term = CASES[name].weak[0]
    project = load(tmp_path, name)
    report = project.fit_sequence()
    assert term in fitted_terms(report), 'The term the fit needs is fitted'
    gains = [
        row['gain']
        for row in report['stages']
        if row['name'] == 'weak_terms'
        and row['status'] == 'accepted'
        and row['accepted'] == [PATHS[term]]
        and 'gain' in row
    ]
    assert len(gains) == 1 and gains[0] > AS_GOOD, (
        'One accepted trial of this term alone names a gain above 4'
    )
    case = CASES[name]
    held = case.best(**{term: case.start[term]})[2]
    assert gains[0] == pytest.approx(case.f_at(held, 1), rel=1e-3), (
        'The gain is F of the fit with the term held, as computed from the formulas'
    )
    told = re.findall(
        r'the sum of squares fell by (\S+) times the reduced chi-square; '
        r'one parameter is kept free above 4(?:\.0+)?$',
        report['table'],
        re.MULTILINE,
    )
    assert [float(number) for number in told] == pytest.approx(gains, rel=1e-6), (
        'The text the command line and the app print gives the same reason and number'
    )


def _two_datasets(tmp_path, name):
    """Write the pattern twice, each with a structure of its own, fitted independently.

    The first one has its best fit. The second one starts from a poor scale.
    """
    alone = load(tmp_path, name)
    fit_once(alone, tmp_path, name)
    best = {term: parameter_of(alone, term).value for term in CASES[name].free}
    files = {path: raw.decode() for path, raw in project_files(name).items()}
    (bank,) = [path for path in files if path.startswith('experiments/')]
    (structure,) = [path for path in files if path.startswith('structures/')]
    files['experiments/second.edi'] = (
        files[bank].replace('data_bank', 'data_second', 1).replace('\nfe ', '\nother ', 1)
    )
    files['structures/other.edi'] = files[structure].replace('data_fe', 'data_other', 1)
    settings = files['analysis/analysis.edi']
    files['analysis/analysis.edi'] = settings.replace(
        '_fitting_mode.type single', '_fitting_mode.type independent'
    )
    write_files(tmp_path / 'both', {path: text.encode() for path, text in files.items()})
    project = edi.Project.load(str(tmp_path / 'both'))
    for parameter in project.free_parameters:
        parameter.free = False
    for term, value in best.items():
        parameter_of(project, term).value = value
        parameter_of(project, term).free = True
    second = project.experiments['second']
    second.linked_structures['other'].scale.value = 20
    second.linked_structures['other'].scale.free = True
    second.instrument_profile.broad_lorentz_x.value = 0
    return project, best


def test_an_independent_dataset_that_would_end_too_high_gives_back_only_itself(tmp_path):
    # As above, zero for the negative term of the first dataset costs more than 2 percent.
    name = 'angle-negative'
    project, best = _two_datasets(tmp_path, name)
    report = project.fit_sequence()
    assert report['status'] == 'completed' and not report['project_restored'], (
        'The other dataset has a result, so the project is not given back'
    )
    assert {term: parameter_of(project, term).value for term in best} == best, (
        'The first dataset keeps the better fit it had'
    )
    scale = project.experiments['second'].linked_structures['other'].scale
    expected = CASES[name].best(x=0.0)[0]['scale']
    assert scale.free and abs(scale.value - expected) < 3 * scale.uncertainty, (
        'The second dataset ends at its own best fit'
    )


def test_an_independent_dataset_whose_first_fit_fails_gets_its_groups(tmp_path):
    # The first dataset has its best fit but for a scale that is off by its uncertainty. Its fit
    # of all ticked terms is given back, for zero costs the negative term more than 2 percent.
    name = 'angle-negative'
    project, best = _two_datasets(tmp_path, name)
    scale = parameter_of(project, 'scale')
    step = CASES[name].best()[1]['scale']
    scale.value = best['scale'] + step
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The second dataset has a result'
    assert abs(scale.value - best['scale']) < 0.1 * step, (
        'The first dataset is fitted in groups, it does not stay at its start'
    )
    assert parameter_of(project, 'x').value == best['x'], 'Its negative term stays where it was'
    second = project.experiments['second'].linked_structures['other'].scale
    assert abs(second.value - CASES[name].best(x=0.0)[0]['scale']) < 3 * second.uncertainty, (
        'The second dataset keeps its own best fit'
    )
