"""Independent decimal bins and calculation round trips at the predicted written state."""

from decimal import Decimal

import numpy as np

from tests.fixtures.project_save.reference import six_digits
from tests.fixtures.saved_spelling.reference import VALUE_SU, saved_pair, spelling


def half_step(token, rule='iucr_19'):
    match = VALUE_SU.fullmatch(token.encode())
    assert match, 'A written-precision bound requires one complete value/uncertainty token'
    value, bracket = (part.decode() if part else '' for part in match.groups())
    if not bracket or not Decimal(bracket):
        return Decimal(0)
    step = Decimal(1).scaleb(Decimal(value).as_tuple().exponent)
    if '.' not in bracket and 'e' not in bracket.lower():
        digits = int(bracket)
        upper = 99 if rule == 'iucr_99' else 19
        while digits > upper and digits % 10 == 0:
            digits //= 10
            step *= 10
        assert 2 <= digits <= upper, (
            'The written IUCr integer bracket must encode the declared digit bound'
        )
    return step / 2


def parameter_state(project, *, include_symmetry=False):
    return [
        (
            p.name,
            p.value,
            p.uncertainty,
            p.free,
            p.user_constrained or (include_symmetry and p.symmetry_constrained),
        )
        for p in project.parameters
    ]


def written_pair(state, *, rule='iucr_19', round_plain=False, given=None):
    _name, value, su, free, dependent = state
    if (free or dependent) and su is not None and su > 0:
        result = saved_pair(value, su, rule)
        radius = half_step(spelling(value, su, rule), rule)
        assert abs(Decimal(str(result[0])) - Decimal(str(value))) <= radius, (
            'The independently predicted written value must remain within half its last digit'
        )
        return result
    # A value no fit moved keeps the digits it was given (ADR-0152, point 7).
    return (six_digits(value) if round_plain and value != given else value), su


def assert_written_parameters(project, before, *, rule='iucr_19', round_plain=False, given=None):
    given = given or [None] * len(before)
    parameters = list(project.parameters)
    assert len(parameters) == len(before), (
        'A written-state calculation must retain the entire original parameter population'
    )
    for parameter, state, start in zip(parameters, before, given, strict=True):
        name, _value, su, free, dependent = state
        assert parameter.name == name and parameter.free is free, (
            'Saving and reopening must retain every parameter identity, order and free flag'
        )
        expected_value, expected_su = written_pair(
            state, rule=rule, round_plain=round_plain, given=start
        )
        assert parameter.value == expected_value, (
            'Every reopened value must match the independent IUCr or fixed-value prediction'
        )
        if (free or dependent) and su is not None and su > 0:
            assert parameter.uncertainty == expected_su, (
                'Every written fitted uncertainty must equal the independent upward-rounded digits'
            )


def predicted_patterns(
    reference, before, unrounded, *, rule='iucr_19', round_plain=False, given=None
):
    given = given or [None] * len(before)
    parameters = list(reference.parameters)
    assert [p.name for p in parameters] == [state[0] for state in before], (
        'The independent written-state vehicle must have the original complete parameter order'
    )
    for parameter, state in zip(parameters, before, strict=True):
        parameter.value = state[1]
        if parameter.free is not state[3]:
            parameter.free = state[3]
        parameter.uncertainty = state[2]
    reference.analysis.calculate()
    for experiment in reference.experiments:
        np.testing.assert_array_equal(
            np.asarray(experiment.data.intensity_calc),
            unrounded[experiment.name],
            err_msg='A fresh raw-state calculation must reproduce every live fit column',
        )
    for parameter, state, start in zip(parameters, before, given, strict=True):
        parameter.value, parameter.uncertainty = written_pair(
            state, rule=rule, round_plain=round_plain, given=start
        )
    reference.analysis.calculate()
    return {
        experiment.name: np.asarray(experiment.data.intensity_calc).copy()
        for experiment in reference.experiments
    }
