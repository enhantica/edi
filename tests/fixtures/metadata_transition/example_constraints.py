"""Give back the examples as they were before a constraint held one of their free parameters.

Both LBCO starts freed the B of La and of Ba, which share a site, and NiO freed two components of
one moment. Older records hold those bytes. Run this file to write the records again.
"""

import difflib
import functools
import hashlib
import json
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BEFORE = '8510296e4'
EXAMPLES = ('lbco-hrpt_start-2', 'lbco-hrpt_start-4', 'nio-d20_synthetic')


@functools.cache
def rows():
    return json.loads(Path(__file__).with_suffix('.json').read_text(encoding='utf-8'))


def previous_content(data):
    """The exact earlier bytes of a changed example file, or the same bytes for any other."""
    row = rows().get(hashlib.sha256(data).hexdigest())
    if row is None:
        return data
    lines = data.decode().splitlines(keepends=True)
    for start, stop, earlier in reversed(row['edits']):
        lines[start:stop] = earlier
    prior = ''.join(lines).encode()
    assert hashlib.sha256(prior).hexdigest() == row['before'], (
        'Only the declared lines may differ from the example without the constraint'
    )
    return prior


def generate():
    files = {}
    for example in EXAMPLES:
        folder = ROOT / f'docs/user/cli/pd-neut-cwl_{example}'
        for path in [folder / 'expected.json', *sorted(folder.glob('project/**/*.edi'))]:
            after, name = path.read_bytes(), path.relative_to(ROOT).as_posix()
            before = subprocess.check_output(['git', 'show', f'{BEFORE}:{name}'], cwd=ROOT)
            if before == after:
                continue
            old, new = (text.decode().splitlines(keepends=True) for text in (before, after))
            changes = difflib.SequenceMatcher(None, new, old, autojunk=False).get_opcodes()
            files[hashlib.sha256(after).hexdigest()] = {
                'name': name,
                'before': hashlib.sha256(before).hexdigest(),
                'edits': [[a, b, old[c:d]] for tag, a, b, c, d in changes if tag != 'equal'],
            }
    Path(__file__).with_suffix('.json').write_text(json.dumps(files, indent=1) + '\n')


if __name__ == '__main__':
    generate()
