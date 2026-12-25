"""Preserve shared record bytes while checking the declared edi pair-count extension."""

import re


def without_pair_count(text):
    matches = re.findall(r'^x-edi\.correlations=(\d+)$', text, re.MULTILINE)
    if not matches:
        assert 'x-edi.correlations' not in text, (
            'The declared pair count must be an unsigned integer'
        )
        return text
    assert len(matches) == 1, 'The edi machine record declares its pair count exactly once'
    free = re.findall(r'^n_free=(\d+)$', text, re.MULTILINE)
    assert len(free) == 1, 'The pair-count bound requires the independently declared free-set size'
    size = int(free[0])
    assert int(matches[0]) <= size * (size - 1) // 2, (
        'The reported correlations cannot exceed the distinct off-diagonal free-parameter pairs'
    )
    return re.sub(r'^x-edi\.correlations=\d+\n', '', text, flags=re.MULTILINE)


RANK_LINES = ('rank_deficiency=0\n', 'undetermined_columns=none\n')


def without_rank_report(text):
    """Take a format 10 record of a full-rank fit back to format 9, which had no rank lines."""
    lines = text.splitlines(keepends=True)
    assert lines.count('format=10\n') == 1 and 'format=9\n' not in lines, (
        'The machine record declares its one format'
    )
    assert all(lines.count(line) == 1 for line in RANK_LINES), (
        'A format 10 record of a full-rank fit says once that every column is determined'
    )
    return ''.join(
        'format=9\n' if line == 'format=10\n' else line for line in lines if line not in RANK_LINES
    )
