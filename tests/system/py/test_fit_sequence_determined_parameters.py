"""Owner 17:45 and 18:00. Check that the sequence keeps only determined terms."""

import re

import edi
import pytest

from tests.fixtures.assistant_sequence.determined_terms import (
    BACKGROUND_A,
    BACKGROUND_B,
    MOMENT_Y,
    MOMENT_Y_TRUTH,
    MOMENT_Z,
    SCALE,
    SHARED_WIDTHS,
    WEAK_SCALE_START,
    X,
    determined_pattern,
)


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
    assert not profile.broad_lorentz_x.free and X not in report['one_fit']['tried'], (
        'The rejected Lorentzian width must remain fixed through the one-fit comparison'
    )


def test_undetermined_magnetic_component_returns_to_neutral_not_its_nonzero_start(tmp_path):
    project = edi.Project.load(determined_pattern(tmp_path / 'project', 'moment'))
    report = project.fit_sequence(givens={'subset': [MOMENT_Y, MOMENT_Z]})
    magnetism = next(row for row in report['stages'] if row['name'] == 'magnetic')
    assert MOMENT_Y in magnetism['accepted'] and MOMENT_Z not in magnetism['accepted'], (
        'The magnetic stage keeps the determined Y component and rejects zero-truth Z'
    )
    kept = {row['path']: row['value'] for row in report['parameters']}
    assert kept[MOMENT_Y] == pytest.approx(MOMENT_Y_TRUTH, rel=0.1), (
        'The independent nonzero Y direction remains a scientifically useful fitted component'
    )
    moment = next(row for row in project.structures['cosio'].atom_site_moment if row.id == 'Co1')
    assert moment.crystalaxis_z.value == 0 and not moment.crystalaxis_z.free, (
        'The hold must set Co1 Z exactly to zero, including when its authored start is 2.0'
    )


def test_correlated_pair_holds_the_insignificant_member_instead_of_the_definite_slope(tmp_path):
    model = edi.Project.load(determined_pattern(tmp_path, 'background-pair'))
    result = model.fit_sequence(givens={'subset': [BACKGROUND_A, BACKGROUND_B]})
    stage = next(row for row in result['stages'] if row['name'] == 'background')
    assert stage['accepted'] == [BACKGROUND_B] and held_report_reason(result, BACKGROUND_A), (
        'Of the strongly correlated polynomial pair, only the independently determined slope '
        'can remain free'
    )
    assert BACKGROUND_A not in result['one_fit']['tried'], (
        'One-fit must preserve the significance decision for the correlated constant direction'
    )


def test_determined_grouped_background_can_keep_an_equal_objective(tmp_path):
    model = edi.Project.load(determined_pattern(tmp_path, 'background-optimal'))
    result = model.fit_sequence(givens={'subset': [BACKGROUND_A]})
    stage = next(row for row in result['stages'] if row['name'] == 'background')
    # The fixture's unit-weight residuals sum to zero, so its authored constant
    # of 80 is already the least-squares solution with nonzero residual variance.
    assert stage['accepted'] == [BACKGROUND_A] and stage['chi_square_after'] == pytest.approx(
        stage['chi_square_before'], rel=1e-12
    ), 'A determined grouped direction may be accepted at an unchanged objective'
    value = next((row for row in result['parameters'] if row['path'] == BACKGROUND_A), {})
    assert value.get('value') == pytest.approx(80) and 0 < (value.get('su') or 0) <= 40, (
        'The equal-quality grouped fit must publish the determined constant and its uncertainty'
    )


def test_undetermined_scale_without_a_neutral_setting_keeps_its_pre_stage_value(tmp_path):
    project = edi.Project.load(determined_pattern(tmp_path, 'weak-scale'))
    scale = project.experiments[0].linked_structures['lbco'].scale
    result = project.fit_sequence(givens={'subset': [SCALE]})
    stage = next(row for row in result['stages'] if row['name'] == 'scale')
    assert SCALE in stage['tried'] and SCALE not in stage['accepted'], (
        'The small authored phase contribution must fail the significance check'
    )
    assert scale.value == WEAK_SCALE_START and not scale.free, (
        'An undetermined phase scale is held at its own pre-stage value'
    )
    trial = result.get('trial')
    assert trial and trial.get('scope') == ['hrpt'] and not result['parameters'], (
        'The unadopted trial must name the HRPT dataset separately from adopted values'
    )
    assert trial['stage'] == result['fits'][-1]['stage'], (
        'The kept start must be reported alongside the scope of the last attempted fit'
    )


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
        (
            'moment',
            MOMENT_Z,
            r'co1.*(?:crystalaxis_z|m[ _-]*z)',
            r'determin|significan|uncertainty|2 s',
        ),
    ],
    ids=['undetermined-width', 'negative-width', 'undetermined-moment'],
)
def test_closing_report_names_the_held_parameter_and_reason(
    tmp_path, variant, term, labels, cause
):
    model = edi.Project.load(determined_pattern(tmp_path / 'project', variant))
    subset = [MOMENT_Y, MOMENT_Z] if variant == 'moment' else [SCALE, X]
    result = model.fit_sequence(givens={'subset': subset})
    reason = held_report_reason(result, term)
    assert re.search(cause, reason, re.IGNORECASE), (
        f'The closing report must name a cause for holding {term}. Read {reason!r}'
    )
    assert any(
        re.search(labels, line, re.IGNORECASE) and re.search(cause, line, re.IGNORECASE)
        for line in result['table'].splitlines()
    ), f'The closing fit table must explain the hold on the named term {term}'


def test_a_copy_of_a_fitted_shared_width_is_not_listed_as_held(tmp_path):
    # ADR-0124: a copy of a shared value is not listed when the shared parameter is fitted, also
    # when the stage of the copy's own dataset was undone.
    model = edi.Project.load(determined_pattern(tmp_path / 'project', 'shared-widths'))
    result = model.fit_sequence()
    leader, copy = (
        f'experiments[{bank}].instrument_profile.broad_lorentz_y' for bank in ('hrpt', 'second')
    )
    assert leader in {row['path'] for row in result['parameters']}, (
        'The shared Lorentzian width is fitted once for both datasets'
    )
    assert any(
        stage['status'] == 'undone' and copy in stage['tried'] for stage in result['stages']
    ), 'The second dataset tries its copy in a stage that is undone'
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
        copy in stage['tried'] and 'fcj_relation_refused' in stage['reason']
        for stage in result['stages']
    ), 'The taken alias name refuses the asymmetry stage of the second dataset'
    assert leader in {row['path'] for row in result['parameters']}, (
        'The shared S/L is fitted once for both datasets'
    )
    assert copy not in {row['path'] for row in result['held']}, (
        'The copy of the fitted S/L does not stand in the held list'
    )
