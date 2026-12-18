"""Preserve FullProf byte pins through the two explicitly selected Auto descents."""

import functools
import hashlib
import json
import re
from pathlib import Path

from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.path_keys import repository_key

RECEIPT = Path(__file__).with_suffix('.json')
REVISION = '37bfe73bc8651d7646cd97e083b3c5ea659c404e'
CASES = ('pd-xray-cwl_pbso4-lab', 'sc-neut-tof_taurine-senju')
FILES = ('project/analysis/analysis.edi', 'PROVENANCE.md')
AUTO_LINE = b'_minimizer.descent auto\n'


@functools.cache
def rows():
    return json.loads(RECEIPT.read_text())['files']


def previous_bytes(name, data):
    row = rows().get(repository_key(name))
    if row is None:
        return data
    assert hashlib.sha256(data).hexdigest() in {row['before_sha256'], row['after_sha256']}, (
        f'{name}: the Auto descent receipt requires the exact merged source bytes'
    )
    return restore(data, row)


@functools.cache
def by_content():
    return {row['after_sha256']: row for row in rows().values()}


def previous_content(data):
    row = by_content().get(hashlib.sha256(data).hexdigest())
    return restore(data, row) if row is not None else data


def saved_analysis(name, data):
    if repository_key(name) not in rows():
        return data
    declarations = re.findall(rb'(?m)^_minimizer\.descent[ \t]+[^\n]*\n', data)
    assert declarations == [AUTO_LINE], 'The saved analysis retains one explicit Auto descent'
    return data.replace(AUTO_LINE, b'', 1)


def check_current(case, root):
    if case in CASES:
        for relative in FILES:
            name = f'docs/user/cli/{case}/{relative}'
            actual = hashlib.sha256((root / name).read_bytes()).hexdigest()
            assert actual == rows()[name]['after_sha256'], (
                f'{name}: the complete live file must match the committed Auto decision'
            )


def generate():
    from tests.fixtures.metadata_transition.schema_six_inputs import (  # noqa: PLC0415
        git,
        reverse_spans,
    )

    files = {}
    for case in CASES:
        for relative in FILES:
            name = f'docs/user/cli/{case}/{relative}'
            before, after = (git('show', f'{rev}:{name}') for rev in (REVISION + '^', REVISION))
            if relative.endswith('.edi'):
                added = AUTO_LINE + b'\n' if case == CASES[1] else AUTO_LINE
                assert after.count(AUTO_LINE) == 1 and after.replace(added, b'', 1) == before, (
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
