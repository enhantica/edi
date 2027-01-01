"""One rule for a fit whose end depends on the machine.

When it applies: the chi-square hardly changes along some parameters, such as a magnetic moment
measured above the ordering temperature. The rounding of the machine then decides after how many
steps the fit meets its stopping rule, and where in the flat valley. Repeat the fit from starts
moved by a millionth to see it, and write what came out as the reason in the record of the case.

When it does not: the fits end in different minima, a value of 2 s.u. or more moves by its
uncertainty, or a pin is simply out of date.

What is compared: the chi-square within what the stopping rule leaves open, and every value the
data determine within its own uncertainty. The number of iterations is not compared.
"""

import json
from pathlib import Path

DETERMINED = 2  # s.u.: a smaller value is not told from zero, and its end is not compared


def flat_end(case, quantities):
    """The pinned quantities of a case as its flat end allows; the same ones without a record."""
    path = Path(__file__).parent / f'{case}.json'
    if not path.is_file():
        return quantities
    record = json.loads(path.read_text(encoding='utf-8'))
    assert record['reason'].strip(), 'A flat end says how it was measured'
    limits = {name: row for name, row in quantities.items() if name != 'iterations'}
    # A fit stops once a step lowers the chi-square by less than this share of it. At most
    # `max_iterations` such steps could still have followed.
    left_open = record['chi_square_tolerance'] * record['max_iterations']
    limits['reduced_chi_square'] = {
        **quantities['reduced_chi_square'],
        'tol_abs': None,
        'tol_rel': left_open,
    }
    for name, (value, uncertainty) in record['values'].items():
        if abs(value) >= DETERMINED * uncertainty:
            limits[f'param.{name}.value'] = {
                'value': value,
                'kind': 'regression-pin',
                'tol_abs': uncertainty,
                'tol_rel': None,
            }
    return limits


def record(report, *, reason, chi_square_tolerance, max_iterations):
    """The record of a case from the full machine report of the fit its pins come from."""
    lines = dict(line.split('=', 1) for line in report.splitlines() if '=' in line)
    names = [key[len('param.') : -len('.value')] for key in lines if key.endswith('.value')]
    return {
        'reason': reason,
        'chi_square_tolerance': chi_square_tolerance,
        'max_iterations': max_iterations,
        'values': {
            name: [float(lines[f'param.{name}.{part}']) for part in ('value', 'uncertainty')]
            for name in names
        },
    }
