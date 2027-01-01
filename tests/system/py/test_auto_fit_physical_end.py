# SPDX-License-Identifier: BSD-3-Clause
"""Auto fit ends with values a specimen and an instrument can have (ADR-0171).

During the run a value may leave its limits, so that the corrections can cure it. One that is
still outside is held at its limit, and the report gives the result and cost of fitting there.
Terms varied along a peak-shape relation are then fixed at their fitted values. The patterns and
their best fits come from textbook formulas (tests/fixtures).
"""

import math
import operator
import re
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import write_files
from tests.fixtures.auto_fit_groups import projects as groups
from tests.fixtures.auto_fit_negative import projects as negative
from tests.fixtures.auto_fit_physical.projects import ATOMS, CASES, WIDTHS, project_files
from tools.testing.project_fixtures import fixture_project

ONE_PERCENT = 1.01
TOUCHING = [name for name, case in CASES.items() if case.touches]
HOLMIUM = 'pd-neut-cwl_ho2banio5-d1b'
YTTRIA = 'pd-neut-cwl_y2o3-spodi'
CERIA = 'pd-xray-cwl_ceo2-round-robin'
LEFT_OUTSIDE = 'Auto fit could not end with physical values only'
TENSOR = 'The displacement tensor of {} in {} is not positive.'
B = 'structure.atom_sites[{}].adp_iso'
PATHS = {
    'fe_b': B.format('Fe'),
    'cr_b': B.format('Cr'),
    'eta_0': 'experiment.peak_profile.mixing_eta_0',
    'eta_1': 'experiment.peak_profile.mixing_eta_1',
}


def load(folder, name):
    """Open the case with its free terms ticked."""
    write_files(folder / name, project_files(name))
    project = edi.Project.load(str(folder / name))
    for term in CASES[name].free:
        parameter_of(project, term).free = True
    return project


def parameter_of(project, term):
    bank, atoms = project.experiments[0], project.structures['fe'].atom_sites
    if term in ATOMS or term == 'adp_iso':
        return atoms[ATOMS.get(term, 'Fe')].adp_iso
    if term in {'scale', 'other'}:
        return bank.linked_structures['fe' if term == 'scale' else term].scale
    if term in {'level', 'slope'}:
        return bank.background_terms[('level', 'slope').index(term)].coef
    if term in {*WIDTHS, 'sigma_0', 'sigma_1'}:
        return getattr(bank.instrument_profile, f'broad_gauss_{term}')
    return getattr(bank.peak_profile, f'mixing_{term}')


def values_of(project, name):
    return {term: parameter_of(project, term).value for term in CASES[name].free}


def held_row(report, path):
    """Return the one row that says why this value is held."""
    rows = [row for row in report['held'] if row['path'] == path]
    assert len(rows) == 1, f'The report names {path} once among what is held'
    assert {'fitted', 'fitted_su', 'chi_square_fitted', 'chi_square_held'} <= set(rows[0]), (
        'The row says what the value would have been and what holding it costs'
    )
    return rows[0]


def shares(project):
    """Return the mixing at the first and the last point of the pattern."""
    profile = project.experiments[0].peak_profile
    return [
        profile.mixing_eta_0.value + profile.mixing_eta_1.value * angle
        for angle in (groups.ANGLES[0], groups.ANGLES[-1])
    ]


def check_told(report, row, value, su):
    """The row gives the fitted value and both chi-squares, and the text gives them too."""
    assert row['fitted'] == pytest.approx(value, abs=su / 2), 'It says what the fit gave'
    assert row['fitted_su'] == pytest.approx(su, rel=0.1), 'It gives the uncertainty of that'
    text = ' '.join(report['table'].split())
    if row['rule'] != 'mixing_outside':
        numbers = [
            float(found[1])
            for found in re.finditer(r'(-?\d+(?:\.\d+)?)\(\d+\)', text)
            if abs(float(found[1]) - row['fitted']) <= row['fitted_su']
        ]
        assert numbers, 'The text gives the value with its uncertainty in brackets'
    # Of several held values the text gives the chi-square without any of the limits, and the end.
    limited = [held['chi_square_fitted'] for held in report['held'] if 'chi_square_fitted' in held]
    for number in (min(limited), report['reduced_chi_square']):
        assert re.search(rf'\b{re.escape(f"{number:.2f}")}', text), 'The text gives both'


@pytest.mark.parametrize('name', CASES)
def test_a_value_outside_its_limits_ends_at_the_limit(tmp_path, name):
    case = CASES[name]
    values, fitted, total = case.limited()
    project = load(tmp_path, name)
    report = project.fit_sequence()
    ended = values_of(project, name)
    for term, limit in case.held.items():
        assert ended[term] == pytest.approx(limit, rel=1e-6, abs=1e-12), (
            f'{term} is held at its limit'
        )
        assert not parameter_of(project, term).free, f'{term} is not fitted any more'
    assert case.sum_at(**ended) <= ONE_PERCENT * total, (
        'The rest is where the best fit with this value held has it'
    )
    for term in fitted:
        if case.touches and term == 'eta_1':
            slope = parameter_of(project, term)
            assert (slope.free, slope.uncertainty) == (False, None), (
                'The slope fitted along the limit is then held without uncertainty'
            )
            share = fitted[term]  # The independent constrained least-squares fit varied the slope.
        else:
            share = parameter_of(project, term).uncertainty
        assert abs(ended[term] - values[term]) <= 2 * share, (
            f'{term} is that of a fit with the value held'
        )
    assert (report['status'], report['warnings']) == ('completed', []), (
        'Nothing in the result is impossible'
    )
    assert not report['project_restored'], 'What the limit costs does not give the project back'


@pytest.mark.parametrize('name', [name for name in CASES if name.startswith('mixing')])
def test_the_text_gives_the_impossible_mixing_and_its_angle(tmp_path, name):
    plain = load(tmp_path / 'plain', name)
    plain.analysis.fit(verbosity='off')
    outside = [
        (angle, share)
        for angle, share in zip((groups.ANGLES[0], groups.ANGLES[-1]), shares(plain), strict=True)
        if not 0 <= share <= 1
    ]
    assert outside, 'The plain fit has an impossible mixing at one end at least'
    if len(outside) == 2 and name == 'mixing-slope-both':
        # The farther end is held first. The other one is what came out after that.
        values, _, _ = CASES[name].first_end()
        angle = groups.ANGLES[0]
        outside[0] = (angle, values['eta_0'] + values['eta_1'] * angle)
    text = ' '.join(load(tmp_path / 'auto', name).fit_sequence()['table'].split())
    told = [
        (float(found[1]), float(found[2]))
        for found in re.finditer(
            r'mixing of bank is held at [01] at ([\d.]+)°: '
            r'fitted it would be (-?[\d.]+) there',
            text,
        )
    ]
    # A mixing that is the same at all angles is told at one of them.
    if len(outside) == 2 and outside[0][1] == pytest.approx(outside[1][1]):
        outside = [(told[0][0], outside[0][1])] if told else outside
    assert len(told) == len(outside), 'One sentence for each end'
    for (angle, share), (angle_told, share_told) in zip(outside, sorted(told), strict=True):
        assert angle_told == pytest.approx(angle), 'It gives the angle'
        assert share_told == pytest.approx(share, abs=0.01), 'It gives the fitted mixing there'


@pytest.mark.parametrize('name', [name for name in CASES if name.startswith('mixing')])
def test_the_mixing_is_between_0_and_1_over_the_whole_pattern(tmp_path, name):
    project = load(tmp_path, name)
    project.fit_sequence()
    assert all(-1e-9 <= share <= 1 + 1e-9 for share in shares(project)), (
        'No angle has an impossible shape'
    )


@pytest.mark.parametrize('name', TOUCHING)
def test_the_report_names_a_mixing_that_touches_its_limit(tmp_path, name):
    plain = load(tmp_path / 'plain', name)
    fitted = plain.analysis.fit(verbosity='off')
    report = load(tmp_path / 'auto', name).fit_sequence()
    level = held_row(report, PATHS['eta_0'])
    own = parameter_of(plain, 'eta_0')
    check_told(report, level, own.value, own.uncertainty)
    assert level['chi_square_fitted'] == pytest.approx(fitted.reduced_chi_square, rel=1e-3), (
        'The physical correction gives the chi-square without the limit'
    )
    # Fit the ordinary model with the closed-form endpoint relation declared
    # explicitly. There is no terminal hold on the slope in this reference fit.
    angle, limit = CASES[name].touches
    tied = load(tmp_path / 'tied', name)
    for term, value in values_of(plain, name).items():
        parameter_of(tied, term).value = value
    tied.analysis.aliases.create(id='mix_level', param=parameter_of(tied, 'eta_0'))
    tied.analysis.aliases.create(id='mix_slope', param=parameter_of(tied, 'eta_1'))
    parameter_of(tied, 'eta_0').free = False
    tied.analysis.constraints.create(expression=f'mix_level = {limit} - {angle} * mix_slope')
    limited = tied.analysis.fit(verbosity='off')
    assert level['chi_square_held'] == pytest.approx(limited.reduced_chi_square, rel=1e-3), (
        'The level gives the chi-square of the independent fit at the limit'
    )
    slopes = [row for row in report['held'] if row['path'] == PATHS['eta_1']]
    assert len(slopes) == 1, 'The final held slope is reported exactly once'
    (slope,) = slopes
    assert slope['value'] == pytest.approx(parameter_of(tied, 'eta_1').value, abs=1e-7), (
        'The stated held slope is where the independent fit along the limit put it'
    )
    assert slope['rule'] == 'mixing_outside' and 'chi_square_held' not in slope, (
        'Fixing the slope at the solved value adds no second fit or cost'
    )


@pytest.mark.parametrize('name', TOUCHING)
def test_the_mixing_just_touches_its_limit_at_one_end(tmp_path, name):
    angle, limit = CASES[name].touches
    values, _, _ = CASES[name].best()
    outside = values['eta_0'] + values['eta_1'] * angle
    assert not 0 <= outside <= 1, 'The best fit leaves the limits at that end'
    project = load(tmp_path, name)
    project.fit_sequence()
    ends = shares(project)
    place = [groups.ANGLES[0], groups.ANGLES[-1]].index(angle)
    assert ends[place] == pytest.approx(limit, abs=1e-6), 'It is at the limit at that end'
    assert 0.01 < ends[1 - place] < 0.99, 'It is well inside at the other end'
    assert parameter_of(project, 'eta_1').value != 0, 'The mixing still changes with the angle'


def test_a_mixing_outside_at_both_ends_touches_both_limits(tmp_path):
    values, _, _ = CASES['mixing-slope-both'].best()
    outside = [values['eta_0'] + values['eta_1'] * groups.ANGLES[place] for place in (0, -1)]
    assert outside[0] < 0 and outside[1] > 1, 'The best fit leaves the limits at both ends'
    project = load(tmp_path, 'mixing-slope-both')
    report = project.fit_sequence()
    assert shares(project) == pytest.approx([0, 1], abs=1e-6), 'It goes from limit to limit'
    rows = [held_row(report, PATHS[term]) for term in ('eta_0', 'eta_1')]
    first, second = sorted(rows, key=operator.itemgetter('chi_square_fitted'))
    steps = [first['chi_square_fitted'], second['chi_square_fitted'], second['chi_square_held']]
    assert steps == sorted(set(steps)), 'Each limit costs something'
    assert any(first['chi_square_held'] == pytest.approx(step) for step in steps[1:]), (
        'The first row gives the step after it, or the end'
    )
    assert steps[2] == pytest.approx(report['reduced_chi_square']), 'The last is the end'
    plain = load(tmp_path / 'plain', 'mixing-slope-both').analysis.fit(verbosity='off')
    assert steps[0] == pytest.approx(plain.reduced_chi_square, rel=1e-3), (
        'The first is the fit without a limit'
    )


@pytest.mark.parametrize(
    ('name', 'term'), [('two-atoms', 'fe_b'), ('mixing-above', 'eta_0'), ('mixing-below', 'eta_0')]
)
def test_the_report_says_what_the_value_would_have_been(tmp_path, name, term):
    case = CASES[name]
    values, uncertainties, _ = case.best()
    plain = load(tmp_path / 'plain', name)
    fitted = plain.analysis.fit(verbosity='off')
    if name != 'two-atoms':
        # The program cuts the tails of a peak, so its own best fit is a little beside the formula.
        values = {term: parameter_of(plain, term).value}
        uncertainties = {term: parameter_of(plain, term).uncertainty}
    report = load(tmp_path / 'auto', name).fit_sequence()
    row = held_row(report, PATHS[term])
    assert row['value'] == pytest.approx(case.held[term], rel=1e-6, abs=1e-12), (
        'It gives the value it is held at'
    )
    check_told(report, row, values[term], uncertainties[term])
    assert row['chi_square_fitted'] == pytest.approx(fitted.reduced_chi_square, rel=1e-3), (
        'It gives the chi-square with the value fitted'
    )
    assert row['chi_square_fitted'] < row['chi_square_held'], 'The limit costs something'
    if len(case.held) == 1:
        assert row['chi_square_held'] == pytest.approx(report['reduced_chi_square'], rel=1e-3), (
            'It gives the chi-square of the end'
        )


def test_the_least_determined_of_two_width_terms_is_held(tmp_path):
    plain = load(tmp_path / 'plain', 'sigma')
    plain.analysis.fit(verbosity='off')
    terms = [parameter_of(plain, f'sigma_{number}') for number in '01']
    sure = [abs(term.value) / term.uncertainty for term in terms]
    assert sure[0] < 2 and sure[1] > 4, 'The first term is hardly determined, the second one well'
    project = load(tmp_path / 'auto', 'sigma')
    project.fit_sequence()
    first, second = (parameter_of(project, f'sigma_{number}') for number in '01')
    assert (first.value, first.free) == (0, False), 'The one the pattern hardly tells is held'
    assert second.free and second.value > 0, 'The other one is fitted, so every width is possible'


def test_the_second_value_is_held_for_the_first_one(tmp_path):
    case = CASES['two-atoms']
    values, uncertainties, _ = case.best()
    without_iron, _, _ = case.best(fe_b=0.0)
    assert values['fe_b'] < -3 * uncertainties['fe_b'], 'Iron fits clearly below zero'
    assert values['cr_b'] > 0 > without_iron['cr_b'], 'Chromium does so only with iron at zero'
    report = load(tmp_path, 'two-atoms').fit_sequence()
    held = {row['path']: row for row in report['held']}
    assert {PATHS['fe_b'], PATHS['cr_b']} <= set(held), 'Both are named'
    assert held[PATHS['cr_b']]['value'] == 0, 'The second one is at zero too'


@pytest.mark.parametrize('name', CASES)
def test_a_plain_fit_still_shows_the_impossible_value(tmp_path, name):
    case = CASES[name]
    term = next(iter(case.held), 'eta_0')
    project = load(tmp_path, name)
    result = project.analysis.fit(verbosity='off')
    assert result.success, 'The fit counts as successful'
    ended = parameter_of(project, term)
    assert ended.free and ended.value != case.held.get(term), 'A plain fit holds nothing'
    if name == 'sigma':
        # The formula has no width at the shortest d with this value.
        assert ended.value < 0, 'It shows what comes out'
        return
    values, uncertainties, _ = case.best()
    assert ended.value == pytest.approx(values[term], abs=5 * uncertainties[term]), (
        'It shows what comes out'
    )


@pytest.mark.parametrize('ticked', [False, True], ids=['nothing-ticked', 'ticked'])
def test_a_clearly_negative_b_of_a_crystal_ends_at_zero(tmp_path, ticked):
    # No extinction makes this fit better, so nothing else explains the negative B.
    name = 'crystal-negative'
    case = negative.CASES[name]
    values, uncertainties, _ = case.best()
    held, _, total = case.best(adp_iso=0.0)
    write_files(tmp_path / name, project_files(name))
    project = edi.Project.load(str(tmp_path / name))
    for parameter in project.free_parameters:
        parameter.free = ticked
    report = project.fit_sequence()
    iron = project.structure.atom_sites['Fe'].adp_iso
    scale = project.experiments[0].linked_structures['fe'].scale.value
    assert iron.value == 0, 'B is at zero'
    assert scale == pytest.approx(held['scale'], rel=1e-4), 'The scale is fitted with B at zero'
    assert report['weighted_sum_of_squares'] == pytest.approx(total, rel=1e-4), (
        'The end is the best fit with B at zero'
    )
    assert (report['status'], report['warnings']) == ('completed', []), 'The run is a good one'
    row = held_row(report, PATHS['fe_b'])
    check_told(report, row, values['adp_iso'], uncertainties['adp_iso'])


@pytest.mark.parametrize('name', ['time-absorbed', 'rough'])
def test_a_negative_b_that_a_correction_cures_is_not_held(tmp_path, name):
    effect = {'time-absorbed': 'effect.absorption', 'rough': 'effect.surface_roughness'}[name]
    write_files(tmp_path / name, project_files(name))
    project = edi.Project.load(str(tmp_path / name))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()
    kept = [row for row in report['stages'] if row['name'] == effect]
    assert kept and kept[-1]['status'] == 'accepted', 'The correction is found and kept'
    iron = project.structure.atom_sites['Fe'].adp_iso
    assert iron.free and iron.value > 0, 'B is fitted and possible'
    assert PATHS['fe_b'] not in {row['path'] for row in report['held']}, 'B is not held'
    assert (report['status'], report['warnings']) == ('completed', []), 'The run is a good one'


def test_the_end_of_ho2banio5_has_no_negative_b(tmp_path):
    shutil.copytree(fixture_project(HOLMIUM), tmp_path / HOLMIUM)
    project = edi.Project.load(str(tmp_path / HOLMIUM))
    for parameter in project.free_parameters:
        parameter.free = False
    report = project.fit_sequence()
    oxygen = project.structure.atom_sites['O1_2'].adp_iso
    assert (oxygen.value, oxygen.free) == (0, False), 'B of O1_2 is held at zero'
    assert all(atom.adp_iso.value >= 0 for atom in project.structure.atom_sites), (
        'No atom has a negative B'
    )
    # A plain fit with this B at zero and the mixing at 0 at the last angle ends at 39.10.
    assert report['reduced_chi_square'] <= 1.01 * 39.10, 'The end is that of a plain fit'
    assert (report['status'], report['warnings']) == ('completed', []), 'The run is a good one'
    # The moments follow symmetry modes, which hold while holmium stays on its line along z.
    tried = {path for row in report['stages'] for path in row['tried']}
    moved = {path for path in tried if '.fract_' in path}
    assert not {f'structure.atom_sites[HO].fract_{axis}' for axis in 'xy'} & moved, (
        'Holmium stays where its modes are'
    )
    assert [path for path in moved if '[O1_1]' in path], 'An atom without a moment is fitted'
    project.save_as(str(tmp_path / 'saved'))
    again = edi.Project.load(str(tmp_path / 'saved'))
    again.calculate()
    data = again.experiments[0].data
    ended = sum(
        ((measured - calculated) / uncertainty) ** 2
        for measured, calculated, uncertainty, status in zip(
            data.intensity_meas,
            data.intensity_calc,
            data.intensity_meas_su,
            data.calc_status,
            strict=True,
        )
        if status == 'incl'
    )
    assert ended == pytest.approx(report['weighted_sum_of_squares'], rel=2e-3), (
        'The saved project has the same fit'
    )


def open_example(folder, example):
    """Open the shipped example with nothing ticked."""
    shutil.copytree(fixture_project(example), folder / example)
    project = edi.Project.load(str(folder / example))
    for parameter in project.free_parameters:
        parameter.free = False
    return project


def test_a_value_that_no_fit_can_put_to_its_limit_is_named(tmp_path):
    # B is the only value fitted. With it at zero there is nothing left to fit.
    name = 'crystal-negative'
    case = negative.CASES[name]
    write_files(tmp_path / name, project_files(name))
    project = edi.Project.load(str(tmp_path / name))
    scale = project.experiments[0].linked_structures['fe'].scale.value
    values, uncertainties, _ = case.best(scale=scale)
    assert values['adp_iso'] < -10 * uncertainties['adp_iso'], 'The best B is far below zero'
    for parameter in project.free_parameters:
        parameter.free = False
    iron = project.structure.atom_sites['Fe'].adp_iso
    iron.free = True
    report = project.fit_sequence()
    assert iron.value == pytest.approx(values['adp_iso'], abs=uncertainties['adp_iso'] / 2), (
        'The project shows what the fit gave'
    )
    assert report['status'] == 'not_physical', 'The run does not call it a good end'
    said = [text for text in report.get('hints') or [] if text.startswith(LEFT_OUTSIDE)]
    assert len(said) == 1, 'One sentence says that a value is left outside its limits'
    named = re.search(r'B of Fe in fe is (-\d+\.\d+)\((\d+)\)', said[0])
    assert named, 'It names the atom and gives its B with the uncertainty'
    assert float(named[1]) == pytest.approx(iron.value, abs=0.001), 'It is the B of the project'
    assert said[0] in report['table'], 'The text of the run has it too'


@pytest.mark.parametrize('name', ['crystal-negative', 'two-atoms', 'mixing-above'])
def test_nothing_is_said_to_be_left_outside_where_the_limit_is_kept(tmp_path, name):
    write_files(tmp_path / name, project_files(name))
    report = edi.Project.load(str(tmp_path / name)).fit_sequence()
    assert any('chi_square_fitted' in row for row in report['held']), 'A value is at its limit'
    assert not any(LEFT_OUTSIDE in text for text in report.get('hints') or []), (
        'None is left outside'
    )


def test_a_tensor_the_project_brought_along_is_named_and_kept(tmp_path):
    project = open_example(tmp_path, YTTRIA)
    tensors = project.structure.atom_site_aniso
    oxygen = tensors['O1']
    # With a term beside the diagonal larger than both on it the displacement along one
    # direction is negative, whatever the third one is.
    oxygen.adp_12.value = 5 * oxygen.adp_11.value
    assert oxygen.adp_12.value**2 > oxygen.adp_11.value * oxygen.adp_22.value, (
        'The tensor is not positive'
    )
    terms = [f'adp_{pair}' for pair in ('11', '22', '33', '12', '13', '23')]
    before = [getattr(oxygen, term).value for term in terms]
    project.experiments[0].linked_structures[0].scale.free = True
    report = project.fit_sequence()
    said = [text for text in report.get('hints') or [] if 'displacement tensor' in text]
    assert said == [TENSOR.format('O1', project.structure.name)], 'It is named, and no other one'
    assert said[0] in report['table'], 'The text of the run has it too'
    assert [getattr(oxygen, term).value for term in terms] == before, 'It is as it was'


def test_a_positive_tensor_is_not_named(tmp_path):
    project = open_example(tmp_path, YTTRIA)
    project.experiments[0].linked_structures[0].scale.free = True
    report = project.fit_sequence()
    assert not any('displacement tensor' in text for text in report.get('hints') or []), (
        'All are positive'
    )


def widths_squared(project, name):
    """Return the squared Gaussian widths of the bank's lines, both wavelengths, by Caglioti."""
    bank = project.experiments[name]
    u, v, w = (getattr(bank.instrument_profile, f'broad_gauss_{term}').value for term in 'uvw')
    waves = (bank.instrument.setup_wavelength, bank.instrument.setup_wavelength_2)
    angles = list(bank.data.two_theta)
    squared = []
    for structure in project.structures:
        for wave in waves:
            # Of a face-centred cell: the indices are all even or all odd.
            for n in (3, 4, 8, 11, 12, 16, 19, 20, 24, 27, 32, 35, 36, 40, 43, 44):
                sine = wave.value * n**0.5 / (2 * structure.cell.length_a.value)
                angle = math.degrees(2 * math.asin(sine)) if sine < 1 else math.inf
                if angles[0] <= angle <= angles[-1]:
                    slope = math.tan(math.radians(angle / 2))
                    squared.append(u * slope**2 + v * slope + w)
    return squared


def test_every_line_of_the_ceria_standard_has_a_width(tmp_path):
    project = open_example(tmp_path, CERIA)
    report = project.fit_sequence()
    assert report['status'] == 'completed', 'The run is a good one'
    squared = widths_squared(project, 'standard')
    assert len(squared) > 40, 'The lines of both structures and both wavelengths are looked at'
    assert min(squared) > 1e-6, 'Each has a Gaussian width above zero, not one of zero'
    path = 'experiments[standard].instrument_profile.broad_gauss_{}'
    row = held_row(report, path.format('w'))
    assert row['rule'] == 'physical_check:width_gauss', 'W is held for that'
    assert row['fitted'] < row['value'], 'It is higher than fitted, so that no width is lost'
    assert row['chi_square_fitted'] < row['chi_square_held'], 'The row says what that costs'
    profile = project.experiments['standard'].instrument_profile
    held = [row for row in report['held'] if row['rule'] == 'physical_check:width_gauss']
    assert sorted(row['path'] for row in held) == [path.format(term) for term in 'uvw'], (
        'The report names W and the two terms fitted along the same limit exactly once'
    )
    fitted = {term['path'] for term in report['parameters']}
    assert not {item['path'] for item in held} & fitted, (
        'Widths fixed on the limit are absent from the free directions'
    )
    for item in held:
        parameter = getattr(profile, item['path'].rsplit('.', 1)[1])
        assert (
            not parameter.free
            and parameter.uncertainty is None
            and parameter.value == item['value']
        ), 'The standard holds each reported width at its settled value without an s.u.'
    u, v, w = (getattr(profile, f'broad_gauss_{term}').value for term in 'uvw')
    # U is below zero, so the curve is lowest at the end of the pattern, 150 degrees.
    last = math.tan(math.radians(75))
    assert u < 0 and 0 < u * last**2 + v * last + w < 0.01 * w, (
        'The width at the last angle is just above zero'
    )
    assert not any(LEFT_OUTSIDE in text for text in report.get('hints') or []), (
        'None is left outside'
    )
    # With U at zero Auto fit ended at 3.6173.
    assert report['reduced_chi_square'] < 3.6173, 'The end is better than with U given up'
