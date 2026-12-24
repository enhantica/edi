"""Measured positions as their file spells them (crysta ADR-0081 point 5), beside older byte pins.

A save writes each unchanged position with the digits of the file it was read from. The older pins
hold the shortest digits, so a comparison checks the saved spelling against the source first.
"""

from decimal import Decimal

AXES = {b'_data.time_of_flight', b'_data.two_theta'}


def _position_rows(contents):
    """The line numbers of the measured loop's rows and the column of its position."""
    lines = contents.splitlines(keepends=True)
    first = next((i for i, line in enumerate(lines) if line.strip() in AXES), None)
    if first is None:
        return lines, range(0), 0
    start = first
    while lines[start - 1].strip() != b'loop_':
        start -= 1
    end = first
    while lines[end].startswith(b'_'):
        end += 1
    stop = end
    while stop < len(lines) and lines[stop].strip():
        stop += 1
    return lines, range(end, stop), first - start


def with_shortest_positions(name, saved, source):
    """Require the source's own positions in the saved bytes, then give them the pins' digits."""
    if not name.startswith('experiments/'):
        return saved
    lines, rows, column = _position_rows(saved)
    given_lines, given_rows, given_column = _position_rows(source)
    given = [given_lines[i].split()[given_column] for i in given_rows]
    assert given, 'The source experiment holds measured positions'
    assert [lines[i].split()[column] for i in rows] == given, (
        'crysta ADR-0081 point 5: a save keeps the digits the file gives each measured position'
    )
    for i, token in zip(rows, given, strict=True):
        fields = lines[i].split(b' ')
        assert fields[column] == token, 'A saved row separates its columns by one space'
        fields[column] = format(Decimal(token.decode()).normalize(), 'f').encode()
        lines[i] = b' '.join(fields)
    return b''.join(lines)
