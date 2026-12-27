"""Owner 17:45 and 18:00. Check that the sequence keeps only determined terms."""

import re
import shutil
from pathlib import Path

import edi
import pytest

from tests.fixtures.assistant_sequence.determined_terms import (
    BACKGROUND_A,
    BACKGROUND_B,
    FIRST_ORDER_RATES,
    GAUSS_W,
    LORENTZ_Y,
    MOMENT_Y,
    MOMENT_Y_TRUTH,
    MOMENT_Z,
    SCALE,
    SHARED_WIDTHS,
    WEAK_SCALE_START,
    X,
    Y,
    determined_pattern,
)

EXAMPLES = Path(__file__).resolve().parents[3] / 'docs/user/cli'


def held_report_reason(report, path):
    return next((row.get('rule', '') for row in report['held'] if row['path'] == path), '')


@pytest.mark.parametrize('variant', ['zero', 'negative'])
def test_weak_or_negative_lorentz_x_is_held_exactly_at_zero(tmp_path, variant):
    project = edi.Project.load(determined_pattern(tmp_path / 'project', variant))
    profile = project.experiments[0].instrument_profile
    report = project.fit_sequence(givens={'subset': [SCALE, X]})
    assert report['status'] == 'completed' and profile.broad_lorentz_x.value == 0, (
        f'The {variant} Lorentzian X term must return to the neutral zero value'
    )
    assert not profile.broad_lorentz_x.free and X not in {
        row['path'] for row in report['parameters']
    }, 'The rejected Lorentzian width must be fixed at the end'


def test_a_moment_component_the_data_do_not_tell_stays_free_and_is_named(tmp_path):
    project = edi.Project.load(determined_pattern(tmp_path / 'project', 'moment'))
    report = project.fit_sequence(givens={'subset': [MOMENT_Y, MOMENT_Z]})
    assert report['status'] == 'completed', 'The run ends with a result'
    kept = {row['path']: row['value'] for row in report['parameters']}
    assert kept[MOMENT_Y] == pytest.approx(MOMENT_Y_TRUTH, rel=0.1), (
        'The component along y is that of the pattern'
    )
    assert not held_report_reason(report, MOMENT_Z), 'A moment is not held for being small'
    assert MOMENT_Z in kept, 'It stays among the fitted parameters'
    size = (kept[MOMENT_Y] ** 2 + kept[MOMENT_Z] ** 2) ** 0.5
    assert size == pytest.approx(MOMENT_Y_TRUTH, rel=0.02), 'The moment has the size it has'
    moment = next(row for row in project.structures['cosio'].atom_site_moment if row.id == 'Co1')
    assert moment.crystalaxis_z.free, 'The component is still marked free'
    assert any(
        re.search(r'co1.*(?:crystalaxis_z|m[ _-]*z)', line, re.IGNORECASE)
        and 'not determined' in line.casefold()
        for line in report['table'].splitlines()
    ), 'The text of the report names the component as not determined'
    assert report['undetermined'] == [MOMENT_Z], 'The report lists it, and no other'


def test_a_correlated_background_pair_stays_fitted_and_is_named(tmp_path):
    # A background needs each of its terms, so neither is held for the correlation.
    model = edi.Project.load(determined_pattern(tmp_path, 'background-pair'))
    result = model.fit_sequence(givens={'subset': [BACKGROUND_A, BACKGROUND_B]})
    pair = {BACKGROUND_A, BACKGROUND_B}
    stage = result['stages'][0]
    assert set(stage['accepted']) == pair and not result['held'], 'Both terms stay fitted'
    assert {stage['pair']['first'], stage['pair']['second']} == pair, 'The report names the pair'
    assert abs(stage['pair']['r']) > 0.99, 'It says how strongly the two are correlated'


def test_determined_grouped_background_can_keep_an_equal_objective(tmp_path):
    model = edi.Project.load(determined_pattern(tmp_path, 'background-optimal'))
    result = model.fit_sequence(givens={'subset': [BACKGROUND_A]})
    stage = result['stages'][0]
    # The fixture's unit-weight residuals sum to zero, so its authored constant
    # of 80 is already the least-squares solution with nonzero residual variance.
    assert stage['accepted'] == [BACKGROUND_A] and stage['chi_square_after'] == pytest.approx(
        stage['chi_square_before'], rel=1e-12
    ), 'A determined grouped direction may be accepted at an unchanged objective'
    value = next((row for row in result['parameters'] if row['path'] == BACKGROUND_A), {})
    assert value.get('value') == pytest.approx(80) and 0 < (value.get('su') or 0) <= 40, (
        'The equal-quality grouped fit must publish the determined constant and its uncertainty'
    )


def test_a_scale_that_the_pattern_hardly_tells_stays_fitted(tmp_path):
    # No model does without a scale, so a small one is not held for being uncertain.
    project = edi.Project.load(determined_pattern(tmp_path, 'weak-scale'))
    scale = project.experiments[0].linked_structures['lbco'].scale
    result = project.fit_sequence(givens={'subset': [SCALE]})
    assert result['status'] == 'completed' and not result['held'], 'The scale is not held'
    (row,) = [row for row in result['parameters'] if row['path'] == SCALE]
    assert 0 < row['value'] < 2 * row['su'], 'It is above zero, within two uncertainties of it'
    assert scale.value == row['value'] != WEAK_SCALE_START and scale.free, (
        'The project has the fitted scale'
    )


def assert_authored_values(result):
    """The pattern has no background, and the authored Lorentzian width."""
    values = {row['path']: (row['value'], row['su']) for row in result['parameters']}
    for path, authored in ((BACKGROUND_A, 0), (Y, LORENTZ_Y)):
        value, su = values[path]
        assert abs(value - authored) < 2 * su, (
            f'{path} must end at its authored value {authored} within two s.u.: {value} ({su})'
        )


def test_a_constant_that_could_stand_for_the_tails_leaves_them_to_the_width(tmp_path):
    # Without the width a high constant takes over the missing tails of the peaks.
    project = edi.Project.load(determined_pattern(tmp_path, 'kept-constant'))
    experiment = project.experiments[0]
    result = project.fit_sequence(givens={'subset': [BACKGROUND_A, Y]})
    assert result['status'] == 'completed' and not result['held'], 'Both terms are fitted'
    assert_authored_values(result)
    width = experiment.instrument_profile.broad_lorentz_y
    assert width.free and experiment.background_terms[0].coef.free, (
        'Both terms stay free in the project'
    )
    assert width.value == pytest.approx(LORENTZ_Y, rel=0.2), (
        f'The width must end near its authored value {LORENTZ_Y}'
    )


@pytest.mark.parametrize(
    ('variant', 'subset'),
    [('trapped-width', [SCALE, Y]), ('trapped-refit', [SCALE, GAUSS_W, Y])],
    ids=['width', 'two-widths'],
)
def test_a_wide_peak_is_fitted_from_the_width_the_project_has(tmp_path, variant, subset):
    # A fit from zero width would settle on the narrow noise.
    plain = edi.Project.load(determined_pattern(tmp_path / 'plain', variant))
    for parameter in plain.parameters:
        parameter.free = False
    bank = plain.experiments[0]
    bank.linked_structures['lbco'].scale.free = True
    bank.instrument_profile.broad_lorentz_y.free = True
    bank.instrument_profile.broad_gauss_w.free = GAUSS_W in subset
    fitted = plain.analysis.fit()
    project = edi.Project.load(determined_pattern(tmp_path / 'auto', variant))
    result = project.fit_sequence(givens={'subset': subset})
    assert result['status'] == 'completed', 'The run ends with a result'
    free = result['n_points'] - len(subset)
    allowed = 4 * len(result['held']) * fitted.reduced_chi_square
    assert result['weighted_sum_of_squares'] <= (
        fitted.reduced_chi_square * free * (1 + 1e-6) + allowed
    ), 'The end is as good as a plain fit of the same terms, but for 4 per term held'
    assert {SCALE, Y} <= {row['path'] for row in result['parameters']}, (
        'The scale and the Lorentzian width stay fitted'
    )


def fitted_first_order_rate(folder, variant):
    term, known, _, _ = FIRST_ORDER_RATES[variant]
    path = f'experiment.instrument_profile.{term}'
    project = edi.Project.load(determined_pattern(folder, variant))
    result = project.fit_sequence(givens={'subset': [path]})
    rate = getattr(project.experiments[0].instrument_profile, term)
    return rate, known, held_report_reason(result, path)


@pytest.mark.parametrize(
    'variant', ['rise-negative-base', 'decay-negative-base', 'rise-vanishing-base']
)
def test_first_order_rate_the_peak_needs_is_fitted_from_the_projects_value(tmp_path, variant):
    rate, known, held = fitted_first_order_rate(tmp_path, variant)
    assert rate.free and not held, (
        f'Without this term there is no valid peak, so it must be fitted, not held as {held!r}'
    )
    assert rate.value == pytest.approx(known, rel=0.02), (
        f'The fit from the project value must return to the known {known}'
    )


def test_a_first_order_rate_the_pattern_does_not_feel_stays_where_it_was(tmp_path):
    # From this start the pattern does not change with the term, so a fit cannot move it.
    path = f'experiment.instrument_profile.{FIRST_ORDER_RATES["rise-positive-base"][0]}'
    project = edi.Project.load(determined_pattern(tmp_path, 'rise-positive-base'))
    rate = getattr(project.experiments[0].instrument_profile, path.rpartition('.')[2])
    before = rate.value
    result = project.fit_sequence(givens={'subset': [path]})
    assert (result['status'], result['project_restored']) == ('handed_back', True), (
        'The run says that it could fit nothing'
    )
    assert rate.value == before, 'The term keeps the value the project had'
    (row,) = result['held']
    assert row['path'] == path and row['rule'] != 'check_failed', 'The report says which check'


@pytest.mark.parametrize(
    ('variant', 'term', 'labels', 'cause'),
    [
        (
            'zero',
            X,
            r'lorentz(?:ian)?[ _-]+x|broad_lorentz_x',
            r'determin|significan|uncertainty|2 s',
        ),
        ('negative', X, r'lorentz(?:ian)?[ _-]+x|broad_lorentz_x', r'negative|sign|below.zero'),
    ],
    ids=['undetermined-width', 'negative-width'],
)
def test_closing_report_names_the_held_parameter_and_reason(
    tmp_path, variant, term, labels, cause
):
    model = edi.Project.load(determined_pattern(tmp_path / 'project', variant))
    result = model.fit_sequence(givens={'subset': [SCALE, X]})
    reason = held_report_reason(result, term)
    assert re.search(cause, reason, re.IGNORECASE), (
        f'The closing report must name a cause for holding {term}. Read {reason!r}'
    )
    assert any(
        re.search(labels, line, re.IGNORECASE) and re.search(cause, line, re.IGNORECASE)
        for line in result['table'].splitlines()
    ), f'The closing fit table must explain the hold on the named term {term}'


def test_a_copy_of_a_fitted_shared_width_is_not_listed_as_held(tmp_path):
    # A copy of a shared value is not listed when the shared parameter is fitted.
    model = edi.Project.load(determined_pattern(tmp_path / 'project', 'shared-widths'))
    result = model.fit_sequence()
    leader = 'experiments[hrpt].instrument_profile.broad_lorentz_y'
    assert leader in {row['path'] for row in result['parameters']}, (
        'The shared Lorentzian width is fitted once for both datasets'
    )
    held = [row['path'] for row in result['held']]
    assert len(held) == len(set(held)), 'The held list names no parameter twice'
    fitted = {row['path'].rsplit('.', 1)[-1] for row in result['parameters']}
    listed = {path for path in held if path.startswith('experiments[second].instrument_profile.')}
    copies = {f'experiments[second].instrument_profile.{width}' for width in SHARED_WIDTHS}
    assert not {path for path in listed & copies if path.rsplit('.', 1)[-1] in fitted}, (
        'No copy of a fitted shared width stands in the held list'
    )
    profiles = [
        model.experiments[bank].instrument_profile.broad_lorentz_y.value
        for bank in ('hrpt', 'second')
    ]
    assert profiles[0] == profiles[1], 'Both datasets end with the one fitted shared width'


def test_a_copy_left_by_a_refused_stage_is_not_listed_when_its_shared_value_is_fitted(tmp_path):
    # ADR-0124, as above, where the stage of the copy's dataset was refused before any fit.
    model = edi.Project.load(determined_pattern(tmp_path / 'project', 'refused-relation'))
    result = model.fit_sequence()
    leader, copy = (f'experiments[{bank}].instrument_profile.asym_fcj_sl' for bank in ('a', 'b'))
    assert any(
        copy in stage['retry_removed'] and 'fcj_relation_refused' in stage['reason']
        for stage in result['stages']
    ), 'The taken alias name refuses the asymmetry stage of the second dataset'
    assert leader in {row['path'] for row in result['parameters']}, (
        'The shared S/L is fitted once for both datasets'
    )
    assert copy not in {row['path'] for row in result['held']}, (
        'The copy of the fitted S/L does not stand in the held list'
    )


@pytest.mark.parametrize('ticked', [True, False], ids=['ticked', 'nothing-ticked'])
def test_a_background_point_inside_an_excluded_region_is_held(tmp_path, ticked):
    # The region covers the points on both sides too, so no measured point tells the middle one.
    folder = tmp_path / 'project'
    shutil.copytree(EXAMPLES / 'pd-neut-cwl_lbco-hrpt' / 'project', folder)
    project = edi.Project.load(str(folder))
    experiment = project.experiments[0]
    _, left, middle, right, _ = experiment.background
    experiment.excluded_regions.create(
        id='gap', start=left.position - 0.5, end=right.position + 0.5
    )
    start = middle.intensity.value
    for parameter in project.free_parameters:
        parameter.free = ticked
    report = project.fit_sequence()

    path = f'experiment.background[{middle.id}].intensity'
    assert report['status'] == 'completed', 'The rest is fitted'
    held = {row['path']: row['rule'].rpartition(':')[2] for row in report['held']}
    assert held.get(path) == 'no_data', 'The report names the point and says why it is held'
    (told,) = [text for text in report['hints'] if 'no data in the fitted range' in text]
    assert told.endswith(f': {middle.id} of {experiment.name}.'), 'The user is told which it is'
    assert (middle.intensity.value, middle.intensity.uncertainty) == (start, None), (
        'It keeps its value, without an uncertainty'
    )
