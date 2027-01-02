"""The digits an earlier save had where a save now has an exact zero or six digits.

The frozen saves were made before two changes of the writer: a right angle has an exact zero
in the Cartesian matrix, where it had the rounding noise of its cosine, and a weight fraction
without an uncertainty has six digits. `settled-decimals.json` names a saved file by the digest
of its present bytes and holds, for each changed word, its line, its place in the line and the
digits it had. Putting these back gives the frozen bytes only if nothing else in the file moved.
"""

import hashlib
import json
import re
from pathlib import Path

PATH = Path(__file__).with_name('settled-decimals.json')
SIX_DIGITS = '_linked_structure.weight_fraction'
ZEROS = re.compile(r'_(atom_sites_cartn_transform\.mat_|expanded_atom_site\.cartn_)')
NOISE = 1e-14  # angstrom; an atom of a large cell has the noise of its matrix times the cell edge


def column(lines, line, word):
    """The name of the item a word of a loop row or of a single item belongs to."""
    words = lines[line].split()
    if words[0].startswith('_'):
        return words[0]
    top = line
    while not lines[top].startswith('_'):
        top -= 1
    names = []
    while lines[top].startswith('_'):
        names.insert(0, lines[top].strip())
        top -= 1
    assert lines[top].strip() == 'loop_', 'A row of values belongs to a loop'
    assert len(names) == len(words), 'Each word of the row belongs to one item'
    return names[word]


def check(name, before, after):
    """A word may only lose rounding noise or the digits after the sixth."""
    if name == SIX_DIGITS:
        assert after == f'{float(before):.6g}' != before, (
            f'{name}: the saved fraction is the earlier one to six digits: {before}, {after}'
        )
    else:
        assert ZEROS.match(name), f'{name}: no other item has changed digits'
        assert after == '0', f'{name}: only an exact zero replaces the noise'
        assert 0 < abs(float(before)) < NOISE, f'{name}: {before} was rounding noise'


def earlier(data):
    """The bytes with the digits an earlier save had; a file without a record as it is."""
    changes = json.loads(PATH.read_text())['files'].get(hashlib.sha256(data).hexdigest())
    if changes is None:
        return data
    lines = data.decode().split('\n')
    for line, word, before in changes:
        parts = re.split(r'(\s+)', lines[line])
        place = [k for k, part in enumerate(parts) if part.strip()][word]
        check(column(lines, line, word), before, parts[place])
        parts[place] = before
        lines[line] = ''.join(parts)
    return '\n'.join(lines).encode()


def restore(folder):
    """Put the earlier digits back into each file of a saved project."""
    for path in sorted(Path(folder).rglob('*.edi')):
        data = path.read_bytes()
        restored = earlier(data)
        if restored != data:
            path.write_bytes(restored)


def changes_between(before, after):
    """Record the words of two saves that differ; any other difference is refused."""
    old, new = before.decode().split('\n'), after.decode().split('\n')
    assert len(old) == len(new), 'The saves have the same lines'
    changes = []
    for line, (a, b) in enumerate(zip(old, new, strict=True)):
        if a == b:
            continue
        words = list(zip(a.split(), b.split(), strict=True))
        for word, (x, y) in enumerate(words):
            if x != y:
                check(column(new, line, word), x, y)
                changes.append([line, word, x])
    return changes
