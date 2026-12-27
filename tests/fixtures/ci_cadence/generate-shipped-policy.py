"""Capture the CI policy of a published edi release; never read candidate files.

The inventory starts from the names in the picture that the release itself carries. A name stays
while the release still has the test, or while identity_migrations.py names what replaced it.
The rest is written to names-gone-in-26.20.txt, each with what the release has in its place.
"""

import json
import re
import subprocess
import sys
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT))

from tests.fixtures.ci_cadence.identity_migrations import MIGRATIONS  # noqa: E402
from tests.fixtures.ci_cadence.inventory import cpp_cases, identity  # noqa: E402

HERE = Path(__file__).parent
BASE = json.loads((HERE / 'baseline.json').read_text())
RELEASE = 'e5a3178b29fdc5535a5df3017e55104ff2d28046'  # 26.20
# The last commit whose runtime table still spells the C++ cases.
SPELLED = '19a125cdd54f45d018c8f8610cbe75c4bbac0010'
FILES = [
    '.github/workflows/ci.yml',
    'tests/test-groups.json',
    'pixi.toml',
    'tools/ci/system-tests-part.sh',
]


def git(*args):
    return subprocess.run(
        ['/usr/bin/git', '-C', str(ROOT), *args], capture_output=True, text=True, check=False
    )


def read(path, commit=RELEASE):
    answer = git('show', commit + ':' + path)
    return answer.stdout if answer.returncode == 0 else None


def table(commit):
    return [
        line.split('\t', 1)[1]
        for line in read('tests/per-pr-runtimes.tsv', commit).splitlines()
        if '\t' in line and not line.startswith('#')
    ]


def fate(path, name, source):
    if source is None:
        return 'the file is gone'
    if path.endswith('.cpp'):
        return 'the case is gone'
    function = name.split('[')[0]
    if re.search(r'def ' + re.escape(function) + r'\b', source):
        return 'the test is there with other parameters'
    return 'the test is gone from its file'


def main():
    listed = {identity(name) for name in table(RELEASE)}
    sources, kept, dropped, gone = {}, [], [], defaultdict(list)
    before = json.loads(read('tests/fixtures/ci_cadence/shipped-policy.json'))
    spelled = {identity(name): name for name in table(SPELLED)}
    for node in before['nodes']:
        path, _, name = spelled.get(node, node).partition('::')
        if node in listed or node in MIGRATIONS:
            kept.append(node)
            continue
        if path not in sources:
            sources[path] = read(path)
        source = sources[path]
        if source and path.endswith('.cpp') and node in cpp_cases(path, source):
            kept.append(node)
            continue
        dropped.append(node)
        gone[path, fate(path, name, source)].append(name)
    snapshot = {
        'repo': BASE['repo'],
        'commit': RELEASE,
        'role': 'regression inputs from release 26.20; the inventory keeps the names '
        'accepted before that the release still has',
        'nodes': kept,
        'gone': dropped,
        'files': {path: read(path) for path in FILES},
        'execution_sources': {path: read(path) for path in BASE['execution_sources']},
    }
    (HERE / 'shipped-policy.json').write_text(json.dumps(snapshot, indent=2) + '\n')
    lines = [
        (
            f'# {sum(map(len, gone.values()))} accepted test names that release 26.20 '
            f'({RELEASE[:9]}) no longer has.'
        ),
        '# Written by generate-shipped-policy.py.',
    ]
    for (path, why), names in sorted(gone.items()):
        lines += ['', f'{path}: {why} ({len(names)})', *('  ' + name for name in names)]
    (HERE / 'names-gone-in-26.20.txt').write_text('\n'.join(lines) + '\n')
    print(len(kept), 'kept,', sum(map(len, gone.values())), 'gone')


if __name__ == '__main__':
    main()
