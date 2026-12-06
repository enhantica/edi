"""Record complete source identities across the ADR-0129 example migration."""

import difflib
import hashlib
import json
import subprocess
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
BEFORE = 'ef09056eb^'
AFTER = 'd4afbc009'


def git(*args):
    return subprocess.check_output(['git', '-C', str(ROOT), *args])


def digest(data):
    return hashlib.sha256(data).hexdigest()


def generate():
    changed = (
        git('diff', '--diff-filter=M', '--name-only', BEFORE, AFTER, '--', 'docs/user/cli')
        .decode()
        .splitlines()
    )
    files = {}
    for name in changed:
        if not (
            ('/project/' in name and name.endswith('.edi'))
            or name.endswith('pd-neut-cwl_lab6-11b-echidna_tch-fcj/expected.json')
        ):
            continue
        previous = git('show', f'{BEFORE}:{name}')
        current = git('show', f'{AFTER}:{name}')
        old = previous.decode().splitlines(keepends=True)
        new = current.decode().splitlines(keepends=True)
        spans = [
            [lo, hi, ''.join(old[old_lo:old_hi])]
            for kind, lo, hi, old_lo, old_hi in difflib.SequenceMatcher(
                None, new, old, autojunk=False
            ).get_opcodes()
            if kind != 'equal'
        ]
        files[name] = {
            'before_sha256': digest(previous),
            'after_sha256': digest(current),
            'spans': spans,
        }
    return {
        'commits': [git('rev-parse', ref).decode().strip() for ref in (BEFORE, AFTER)],
        'files': files,
    }


if __name__ == '__main__':
    (HERE / 'microstructure-inputs.json').write_text(json.dumps(generate(), indent=2) + '\n')
