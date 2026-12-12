"""Preserve FullProf byte pins through the two explicitly selected Auto descents."""

import functools
import json
from pathlib import Path

from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.metadata_transition.schema_six_inputs import digest, git, reverse_spans
from tests.fixtures.path_keys import repository_key

RECEIPT = Path(__file__).with_suffix('.json')
REVISION = '37bfe73bc8651d7646cd97e083b3c5ea659c404e'
CASES = ('pd-xray-cwl_pbso4-lab', 'sc-neut-tof_taurine-senju')
FILES = ('project/analysis/analysis.edi', 'PROVENANCE.md')


@functools.cache
def rows():
    return json.loads(RECEIPT.read_text())['files']


def previous_bytes(name, data):
    row = rows().get(repository_key(name))
    return restore(data, row) if row is not None else data


def check_current(case, root):
    if case in CASES:
        for relative in FILES:
            name = f'docs/user/cli/{case}/{relative}'
            assert digest((root / name).read_bytes()) == rows()[name]['after_sha256'], (
                f'{name}: the complete live file must match the committed Auto decision'
            )


def generate():
    files = {}
    for case in CASES:
        for relative in FILES:
            name = f'docs/user/cli/{case}/{relative}'
            before, after = (git('show', f'{rev}:{name}') for rev in (REVISION + '^', REVISION))
            if relative.endswith('.edi'):
                line = b'_minimizer.descent auto\n'
                added = line + b'\n' if case == CASES[1] else line
                assert after.count(line) == 1 and after.replace(added, b'', 1) == before, (
                    f'{name}: the declared Auto selector is the only analysis change'
                )
            else:
                heading = b'\n**Descent named 2026-12-12.**'
                assert after.partition(heading)[:2] == (before, heading), (
                    f'{name}: the provenance retains its full text and appends the Auto rationale'
                )
            files[name] = reverse_spans(before, after)
    RECEIPT.write_text(json.dumps({'revision': REVISION, 'files': files}, indent=2) + '\n')


if __name__ == '__main__':
    generate()
