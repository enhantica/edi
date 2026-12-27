"""Give back the examples as they were before December's changes of four of them.

Both LBCO starts freed the B of La and of Ba, which share a site, and NiO freed two components of
one moment; a constraint now holds one of each pair. Sucrose now starts from another cell and keeps
its extracted intensities. Later every example's grey line was written anew, the cubic Ho2O3 beside
Ho2BaCuO5 got one cell length (10.545 in place of 10.5767 for b and c), and the joint PbSO4 example
frees its neutron wavelength. Older records hold the earlier bytes. Run this file to write the
edits again.
"""

import difflib
import functools
import hashlib
import json
import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
BEFORE = {
    'pd-neut-cwl_lbco-hrpt_start-2': '8510296e4',
    'pd-neut-cwl_lbco-hrpt_start-4': '8510296e4',
    'pd-neut-cwl_nio-d20_synthetic': '8510296e4',
    'pd-xray-cwl_sucrose-11bm': 'c41be5565',
}
# The commit before the new grey lines; each example is changed once before it and once after.
RENEWED = '220f305d3'


@functools.cache
def rows():
    return json.loads(Path(__file__).with_suffix('.json').read_text(encoding='utf-8'))


def previous_content(data):
    """The exact earlier bytes of a changed example file, or the same bytes for any other."""
    row = rows().get(hashlib.sha256(data).hexdigest())
    if row is None:
        return data
    return previous_content(reversed_edits(data, row))


def reversed_edits(data, row):
    lines = data.decode().splitlines(keepends=True)
    for start, stop, earlier in reversed(row['edits']):
        lines[start:stop] = earlier
    prior = ''.join(lines).encode()
    assert hashlib.sha256(prior).hexdigest() == row['before'], (
        'Only the declared lines may differ from the example as it was before'
    )
    return prior


def held_again(data, source):
    """Take back the free mark that a saved file holds since its example frees a value."""
    now, before = (text.splitlines() for text in (source, previous_content(source)))
    freed = [new for new, old in zip(now, before, strict=False) if new == old + b'()']
    for line in freed:
        tag, value = line.split()
        saved = re.compile(
            rb'(?m)^(' + re.escape(tag) + rb'[ \t]+' + re.escape(value[:-2]) + rb')\(\)$'
        )
        data, count = saved.subn(rb'\1', data)
        assert count == 1, 'A save keeps the free mark of a value that the example frees'
    return data


def shown(commit, name):
    return subprocess.check_output(['git', 'show', f'{commit}:{name}'], cwd=ROOT)


def example_files(example):
    folder = ROOT / f'docs/user/cli/{example}'
    return [
        path.relative_to(ROOT).as_posix()
        for path in [folder / 'expected.json', *sorted(folder.glob('project/**/*.edi'))]
    ]


def renewed_files():
    listed = ['git', 'diff', '--name-only', RENEWED, '--', 'docs/user/cli']
    names = subprocess.check_output(listed, cwd=ROOT, text=True).splitlines()
    return [name for name in names if name.endswith(('.edi', '/expected.json'))]


def generate():
    files = {}
    changes = [
        (name, shown(commit, name), shown(RENEWED, name))
        for example, commit in BEFORE.items()
        for name in example_files(example)
    ]
    changes += [
        (name, shown(RENEWED, name), (ROOT / name).read_bytes()) for name in renewed_files()
    ]
    for name, before, after in changes:
        if before == after:
            continue
        old, new = (text.decode().splitlines(keepends=True) for text in (before, after))
        edits = difflib.SequenceMatcher(None, new, old, autojunk=False).get_opcodes()
        files[hashlib.sha256(after).hexdigest()] = {
            'name': name,
            'before': hashlib.sha256(before).hexdigest(),
            'edits': [[a, b, old[c:d]] for tag, a, b, c, d in edits if tag != 'equal'],
        }
    Path(__file__).with_suffix('.json').write_text(json.dumps(files, indent=1) + '\n')


if __name__ == '__main__':
    generate()
