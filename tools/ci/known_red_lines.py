# SPDX-License-Identifier: BSD-3-Clause
"""Check that inherited known-red source locations still hold the base line."""

import argparse
import re
import subprocess
import tomllib
from functools import cache
from pathlib import Path

LIST = Path('tools/ci/known-reds.toml')
LOCATION = re.compile(r'^(?:[\w.]+ )?((?:app|docs|tests)/[^\s():]+\.(?:cpp|js|py|qml))[:(](\d+)')
REVIEW = (
    'Run the test. Remove the entry when green, or record the location of the failure '
    'you observed if it still fails.'
)


@cache
def _source(ref, path):
    result = subprocess.run(
        ['git', 'show', f'{ref}:{path}'], capture_output=True, text=True, check=False
    )
    return result.stdout.splitlines() if result.returncode == 0 else []


def check(rows, prior, read) -> bool:
    """Name inherited locations that changed and return whether the list passes."""
    ok = True
    for row in rows:
        node = row['nodeid']
        old = prior.get(node, {})
        if row != old:
            print(f'{node}: entry changed since the base. {REVIEW}')
        for field in ('error', 'setup_error'):
            value = row.get(field, '')
            if value != old.get(field, '') or not (pin := LOCATION.match(value)):
                continue
            path, line = pin[1], int(pin[2])
            before, after = read(path)
            if before == after:
                continue
            if 0 < line <= min(len(before), len(after)):
                text = before[line - 1]
                unique = before.count(text) == after.count(text) == 1
                if unique and text.strip() and after[line - 1] == text:
                    continue
            print(f'{node} {field}: {path}:{line} no longer has the unique base line. {REVIEW}')
            ok = False
    return ok


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', default='origin/dev')
    args = parser.parse_args()
    base = subprocess.check_output(
        ['git', 'rev-parse', '--verify', '--end-of-options', f'{args.base}^{{commit}}'], text=True
    ).strip()
    old = subprocess.check_output(['git', 'show', f'{base}:{LIST}'], text=True)
    prior = {row['nodeid']: row for row in tomllib.loads(old).get('test', [])}
    rows = tomllib.loads(LIST.read_text(encoding='utf-8')).get('test', [])
    return int(not check(rows, prior, lambda path: (_source(base, path), _source('HEAD', path))))


if __name__ == '__main__':
    raise SystemExit(main())
