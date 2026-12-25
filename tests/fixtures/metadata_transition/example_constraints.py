"""Give back the examples as they were before December's changes of four of them.

Both LBCO starts freed the B of La and of Ba, which share a site, and NiO freed two components of
one moment; a constraint now holds one of each pair. Sucrose now starts from another cell and keeps
its extracted intensities. Older records hold the earlier bytes. Run this file to write the edits
again.
"""

import difflib
import functools
import hashlib
import json
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BEFORE = {
    'pd-neut-cwl_lbco-hrpt_start-2': '8510296e4',
    'pd-neut-cwl_lbco-hrpt_start-4': '8510296e4',
    'pd-neut-cwl_nio-d20_synthetic': '8510296e4',
    'pd-xray-cwl_sucrose-11bm': 'c41be5565',
}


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
        'Only the declared lines may differ from the example as it was before'
    )
    return prior


def generate():
    files = {}
    for example, commit in BEFORE.items():
        folder = ROOT / f'docs/user/cli/{example}'
        for path in [folder / 'expected.json', *sorted(folder.glob('project/**/*.edi'))]:
            after, name = path.read_bytes(), path.relative_to(ROOT).as_posix()
            before = subprocess.check_output(['git', 'show', f'{commit}:{name}'], cwd=ROOT)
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
