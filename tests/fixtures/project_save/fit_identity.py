"""Which points and weight each experiment had in a saved fit (edi ADR-0152)."""

import re

LOOP = re.compile(rb'(?m)^loop_\r?\n((?:_fit_result_bank\.\S+[ \t]*\r?\n)+)((?:[^\s_#][^\n]*\n)+)')
DIGEST, WEIGHT = b'_fit_result_bank.points_digest', b'_fit_result_bank.dataset_weight'


def without_identity(saved, weights):
    """The saved analysis before the two columns, after checking what they hold.

    `weights` gives the weight of each experiment in the fit.
    """
    (loop,) = LOOP.finditer(saved)
    names = loop[1].split()
    assert names[-2:] == [DIGEST, WEIGHT], 'A fit states the points and weight of each experiment'
    rows = [line.split() for line in loop[2].splitlines()]
    assert all(len(row) == len(names) for row in rows), 'Every row fills each column once'
    assert all(re.fullmatch(rb'[0-9a-f]{16}', row[-2]) for row in rows), (
        'A digest of points has 16 lowercase hex digits'
    )
    assert {row[0].decode(): float(row[-1]) for row in rows} == weights, (
        'Every experiment keeps the weight it had in the fit'
    )
    lines = [*names[:-2], *(b' '.join(row[:-2]) for row in rows)]
    return saved[: loop.start(1)] + b'\n'.join(lines) + b'\n' + saved[loop.end() :]
