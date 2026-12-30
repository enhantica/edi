# SPDX-License-Identifier: BSD-3-Clause
"""Carry inherited known-red line numbers when the authored source is unchanged."""

import argparse
import re
import subprocess
import tomllib
from functools import cache
from pathlib import Path

LIST = Path('tools/ci/known-reds.toml')
LOCATION = re.compile(r'^(?:[\w.]+ )?((?:app|docs|tests)/[^\s():]+\.(?:cpp|js|py|qml)[:(])(\d+)')


@cache
def _source(ref, path):
    result = subprocess.run(
        ['git', 'show', f'{ref}:{path}'], capture_output=True, text=True, check=False
    )
    return result.stdout.splitlines() if result.returncode == 0 else []


def _carried(before, after, line):
    if before == after:
        return line
    if 0 < line <= len(before):
        text = before[line - 1]
        if text.strip() and before.count(text) == after.count(text) == 1:
            return after.index(text) + 1
    return None


def repair(text, prior, read, *, write=False) -> tuple[str, bool]:
    """Report changed entries, and move only an inherited entry with one exact source line."""
    blocks = re.split(r'(?m)^\[\[test\]\]', text)
    pending = False
    for index, block in enumerate(blocks[1:], 1):
        row = tomllib.loads('[[test]]' + block)['test'][0]
        node = row['nodeid']
        old = prior.get(node, {})
        inherited = row == old
        if not inherited:
            print(f'{node}: entry changed since the base; review it against a current result')
        updated = block
        for field in ('error', 'setup_error'):
            value = row.get(field, '')
            if value != old.get(field, '') or not (pin := LOCATION.search(value)):
                continue
            path, line = pin[1][:-1], int(pin[2])
            target = _carried(*read(path), line)
            if target == line:
                continue
            detail = (
                'changed, disappeared or is ambiguous' if target is None else f'should be {target}'
            )
            print(f'{node} {field}: {path}:{line} {detail}')
            if target is not None and write and inherited:
                pattern = rf'(?m)^([ \t]*{field}[ \t]*=.*?{re.escape(pin[1])}){line}(?![0-9])'
                updated, count = re.subn(pattern, rf'\g<1>{target}', updated, count=1)
                pending |= not count
            else:
                pending = True
        blocks[index] = updated
    return '[[test]]'.join(blocks), pending


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', default='origin/dev')
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument('--check', action='store_true')
    mode.add_argument('--write', action='store_true')
    args = parser.parse_args()
    base = subprocess.check_output(
        ['git', 'rev-parse', '--verify', '--end-of-options', f'{args.base}^{{commit}}'], text=True
    ).strip()
    old = subprocess.check_output(['git', 'show', f'{base}:{LIST}'], text=True)
    prior = {row['nodeid']: row for row in tomllib.loads(old).get('test', [])}
    text = LIST.read_text(encoding='utf-8')
    updated, pending = repair(
        text, prior, lambda path: (_source(base, path), _source('HEAD', path)), write=args.write
    )
    if updated != text:
        LIST.write_text(updated, encoding='utf-8')
    if pending:
        print(f'Run python3 tools/ci/known_red_lines.py --base {base} --write.')
        print(
            'For unresolved entries, run the test. Remove the entry when green, '
            'or record the new line when the same assertion still fails.'
        )
    return int(args.check and pending)


if __name__ == '__main__':
    raise SystemExit(main())
