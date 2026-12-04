"""Project frozen NCaF writer pins to tied-coordinate precision (crysta 2d3457062)."""

import hashlib
import re

BEFORE = 'da93cf66a299a5a07e6f671651c8248ec72988d78235fe862d17bb9f52607c8d'
AFTER = 'c1cecaddb678466cf85b5b76f79e4099fce89629a049f3916d7fba1bd7976a3e'


def tied_decimal_pin(archived):
    """Keep the original layout and advance only the six dependent tokens."""
    assert hashlib.sha256(archived).hexdigest() == BEFORE, (
        'The tied-decimal projection requires the complete prior NCaF writer pin'
    )
    for site, old in ((b'Al Al', b'0.25171'), (b'Na Na', b'0.08481'), (b'F3 F', b'0.4612')):
        row = re.compile(
            rb'^('
            + site
            + rb' ('
            + re.escape(old)
            + rb'0)\(\d+\)) '
            + re.escape(old + b' ' + old)
            + rb'(?= a 8 )',
            re.MULTILINE,
        )
        archived, count = row.subn(rb'\1 \2 \2', archived)
        assert count == 1, 'Each NCaF site on 8a has exactly two coordinates tied to x'
    assert hashlib.sha256(archived).hexdigest() == AFTER, (
        'The new NCaF regression pin contains the original bytes with parent decimals on y and z'
    )
    return archived
