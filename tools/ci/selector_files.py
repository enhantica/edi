# SPDX-License-Identifier: BSD-3-Clause
"""The test files CI's selector job runs, one a line: ci-shards.json `selector`.

With the word builders, the files of the job `app builders` instead: ci-shards.json `builders`.
With the word performance, the files of the job `performance`, which compare times it measured.
With --ignore, each line is --ignore=<file>, for the runs that leave them out. Without another word
it names the files of both jobs, since no other run has the times.
With the word outside alone, the pytest options that leave out what no job can run: the group
outside-ci of tests/test-groups.json, where each test has its reason.
"""

import json
import sys
from pathlib import Path

SHARDS = Path(__file__).with_name('ci-shards.json')
GROUPS = Path(__file__).resolve().parents[2] / 'tests/test-groups.json'
LISTS = json.loads(SHARDS.read_text(encoding='utf-8'))
FILES = LISTS['selector']


def outside() -> list[dict]:
    """The tests that no CI job can run, in lots of one reason each."""
    return json.loads(GROUPS.read_text(encoding='utf-8'))['groups']['outside-ci']['tests']


if __name__ == '__main__':
    words = sys.argv[1:]
    prefix = '--ignore=' if '--ignore' in words else ''
    chosen = next((LISTS[name] for name in ('builders', 'performance') if name in words), FILES)
    if words == ['--ignore']:
        chosen = [*FILES, *LISTS['performance']]
    if words == ['outside']:
        prefix = ''
        chosen = [
            f'--{"deselect" if "::" in name else "ignore"}={name}'
            for lot in outside()
            for name in lot['names']
        ]
    sys.stdout.reconfigure(newline='\n')
    print('\n'.join(prefix + name for name in chosen))
