"""Compare measured positions as their files spell them (ADR-0081 point 5).

The byte pins were frozen when a save wrote every position with its shortest digits.
"""

import re

_POSITION = (b'_data.time_of_flight', b'_data.two_theta')
_LOOP = re.compile(rb'(?m)^loop_\n((?:_[^\n]+\n)+)((?:(?!loop_)[^\n_#][^\n]*(?:\n|\Z))+)')


def _tables(data):
    for table in _LOOP.finditer(data):
        tags = table[1].split()
        if tags[0] in _POSITION:
            yield table


def positions(data):
    return [
        row.split(None, 1)[0].decode() for table in _tables(data) for row in table[2].splitlines()
    ]


def shortest_positions(data):
    """Write each position of an experiment with its shortest digits, as the pins hold it."""

    def respelled(row):
        token, rest = re.fullmatch(rb'(\S+)(.*)', row, re.DOTALL).groups()
        return repr(float(token)).removesuffix('.0').encode() + rest

    for table in reversed(list(_tables(data))):
        rows = b''.join(respelled(row) for row in table[2].splitlines(keepends=True))
        data = data[: table.start(2)] + rows + data[table.end(2) :]
    return data


def check_source_spelling(saved, source):
    """Require each saved position to read exactly as in the file it came from."""
    given = {}
    for token in positions(source):
        given.setdefault(float(token), token)
    written = positions(saved)
    assert written == [given.get(float(token)) for token in written], (
        'ADR-0081 point 5: a save writes each measured position as its file spells it'
    )
    return len(written)
