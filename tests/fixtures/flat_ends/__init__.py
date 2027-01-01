"""One rule for a fit whose end depends on the machine.

When it applies: the chi-square hardly changes along some parameters, such as a magnetic moment
measured above the ordering temperature. The rounding of the machine then decides after how many
steps the fit meets its stopping rule, and where in the flat valley. Repeat the fit from starts
moved by a millionth to see it, and write what came out as the reason in the record of the case.

When it does not: the fits end in different minima, a value of 2 s.u. or more moves by its
uncertainty, or a pin is simply out of date.

What is compared: the chi-square within a limit that follows from the stopping rule and from the
measured spread, and every value the data determine within its own uncertainty. The number of
iterations has only an upper limit, twice the most that were seen. Values of another program and
values with a pin keep their limits.
"""

import json
import math
from pathlib import Path

HERE = Path(__file__).parent
DETERMINED = 2  # s.u.: a smaller value is not told from zero, and its end is not compared
# A few starts do not show the whole valley. For the cobalt silicate scan 5 starts ended within
# 0.074 % of each other and 24 starts within 0.32 %, which is 4.3 times as much.
SPREADS = 5
WIDEST = 0.005  # of the chi-square, however many iterations a project allows


def measured(record):
    """Refuse a record that does not say how the flat end was measured."""
    assert str(record.get('reason', '')).strip(), 'A flat end says how it was measured'
    for name in ('starts', 'spread', 'largest_move_su', 'most_iterations'):
        value = record.get(name)
        assert type(value) in {int, float} and math.isfinite(value), (
            f'A flat end is measured: its record has no number for {name}'
        )
    assert record['starts'] >= 2 and record['spread'] > 0, (
        'A flat end is measured: at least two starts ended at different chi-squares'
    )
    assert 0 <= record['largest_move_su'] < 1, (
        'This is no flat end: a value the data determine moved by its own uncertainty'
    )


def chi_square_limit(record):
    """The smallest of three limits, as a share of the chi-square."""
    # A fit stops once a step lowers the chi-square by less than the tolerance. At most
    # `max_iterations` such steps could still have followed.
    left_open = record['chi_square_tolerance'] * record['max_iterations']
    return min(left_open, SPREADS * record['spread'], WIDEST)


def flat_end(case, quantities, folder=HERE):
    """The pinned quantities of a case as its flat end allows; the same ones without a record."""
    path = Path(folder) / f'{case}.json'
    if not path.is_file():
        return quantities
    record = json.loads(path.read_text(encoding='utf-8'))
    measured(record)
    assert 'reduced_chi_square' in quantities, 'A flat end needs a pinned chi-square'
    for name in ('reduced_chi_square', 'iterations'):
        assert name not in quantities or quantities[name]['kind'] == 'regression-pin', (
            f'A flat end does not replace the value of another program: {name}'
        )
    limits = dict(quantities)
    if 'iterations' in quantities:
        # From none to twice the most seen, written as a value and its tolerance.
        most = record['most_iterations']
        limits['iterations'] = {**quantities['iterations'], 'value': most, 'tol_abs': most}
    limits['reduced_chi_square'] = {
        **quantities['reduced_chi_square'],
        'tol_abs': None,
        'tol_rel': chi_square_limit(record),
    }
    for name, (value, uncertainty) in record['values'].items():
        key = f'param.{name}.value'
        assert key not in quantities, (
            f'A flat end does not replace a value that is already pinned: {key}'
        )
        if abs(value) >= DETERMINED * uncertainty:
            limits[key] = {
                'value': value,
                'kind': 'regression-pin',
                'tol_abs': uncertainty,
                'tol_rel': None,
            }
    return limits


def record(report, quantities, **measurement):
    """The record of a case from the full machine report of the fit its pins come from.

    `measurement` holds the reason, chi_square_tolerance, max_iterations, starts, spread (of the
    chi-square, as a share of it), largest_move_su and most_iterations. Values with a pin are left
    out.
    """
    lines = dict(line.split('=', 1) for line in report.splitlines() if '=' in line)
    names = [key[len('param.') : -len('.value')] for key in lines if key.endswith('.value')]
    measured(measurement)
    return {
        **measurement,
        'values': {
            name: [float(lines[f'param.{name}.{part}']) for part in ('value', 'uncertainty')]
            for name in names
            if f'param.{name}.value' not in quantities
        },
    }
