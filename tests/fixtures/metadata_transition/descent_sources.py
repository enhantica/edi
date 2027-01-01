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
COMBINED_LINE = b'_minimizer.descent combined\n'
RENAME_NOTE = (
    b'\n**Descent renamed 2026-12-24.** The descent `auto` is now called `combined`, '
    b'so the project names\n`_minimizer.descent combined`. The fit is the same one.\n'
)
# On 2026-12-24 the taurine record also corrected the numbers behind its choice of descent.
TAURINE_CORRECTION = re.compile(
    rb'\*\*Descent named 2026-12-12\.\*\*.*?called `combined`.*?All three reach the same minimum, '
    rb'the one described above\.\n',
    re.DOTALL,
)
TAURINE_BEFORE = (
    b'**Descent named 2026-12-12.** Fast descent became the default descent. From this start it '
    b'stops at reduced chi-square\n163.06, above the 138.73 the two-trial descent reaches, so the '
    b'project names `_minimizer.descent auto` and fits as\nbefore (measured with '
    b'`crysta fit --descent` on crysta `47566c4b`).\n'
)


@functools.cache
def rows():
    return json.loads(RECEIPT.read_text())['files']


def before_rename(data):
    """Undo the rename of Auto to Combined; the receipt then checks every byte that is left."""
    if data.endswith(RENAME_NOTE):
        return data.removesuffix(RENAME_NOTE)
    if TAURINE_CORRECTION.search(data):
        return TAURINE_CORRECTION.sub(lambda _: TAURINE_BEFORE, data, count=1)
    return data.replace(COMBINED_LINE, AUTO_LINE, 1)


def previous_bytes(name, data):
    row = rows().get(repository_key(name))
    if row is None:
        return data
    data = before_rename(data)
    assert hashlib.sha256(data).hexdigest() in {row['before_sha256'], row['after_sha256']}, (
        f'{name}: the Auto descent receipt requires the exact merged source bytes'
    )
    return restore(data, row)


@functools.cache
def by_content():
    return {row['after_sha256']: row for row in rows().values()}


def previous_content(data):
    former = before_rename(data)
    row = by_content().get(hashlib.sha256(former).hexdigest())
    return restore(former, row) if row is not None else data


def saved_analysis(name, data):
    if repository_key(name) not in rows():
        return data
    declarations = re.findall(rb'(?m)^_minimizer\.descent[ \t]+[^\n]*\n', data)
    assert declarations == [COMBINED_LINE], (
        'The saved analysis retains one explicit Combined descent'
    )
    return data.replace(COMBINED_LINE, b'', 1)


def check_current(case, root, *, examples=Path('docs/user/cli')):
    if case in CASES:
        for relative in FILES:
            name = f'docs/user/cli/{case}/{relative}'
            live = (root / examples / case / relative).read_bytes()
            former = before_rename(live)
            assert former != live, f'{name}: the live file names the descent Combined'
            assert hashlib.sha256(former).hexdigest() == rows()[name]['after_sha256'], (
                f'{name}: only the rename to Combined may differ from the committed Auto decision'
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
