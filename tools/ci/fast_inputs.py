# SPDX-License-Identifier: BSD-3-Clause
"""Select the fast Linux test groups from the tree CI will build."""

from __future__ import annotations

import argparse
import re
import sys

from tools.ci.crysta_inputs import COMMIT, comparison, covers, git, known

GROUPS = {
    'core': ('core', 'tests/unit', 'tests/integration/py'),
    'cli': ('docs/user/cli', 'lib/edi/__main__.py', 'tools/comparison', 'tools/data'),
    'app': ('app', 'assets', 'tests/integration/app', 'tests/system/app', 'tools/icons'),
    'lessons': ('docs/user/lessons', 'tools/docs'),
}
# Undo and redo cross the core and the app; two app programs test them, for about 12 minutes.
HISTORY = re.compile(
    r'(?:core/(?:src|include/edi)/(?:history|fit_|sequence_undo)'
    r'|app/src/(?:project|fit)_view_model|app/tests/(?:scan_save|load_attempt)_tests\.)'
)
EVERYTHING = {*GROUPS, 'history'}
INERT = ('docs', 'website', '.github/ISSUE_TEMPLATE')


def groups(paths: list[str]) -> set[str]:
    """Unknown and shared inputs may affect every group; `history` needs a file of its own."""
    selected = {'history'} if any(map(HISTORY.match, paths)) else set()
    for path in paths:
        matched = {name for name, entries in GROUPS.items() if covers(list(entries), path)}
        if HISTORY.match(path):
            matched.add('app')
        if not matched and covers(['lib'], path):
            matched = {'core', 'cli', 'app'}
        if not matched and not (
            covers(list(INERT), path) or ('/' not in path and path.endswith('.md'))
        ):
            return selected | set(GROUPS)
        selected.update(matched)
    if 'lessons' in selected:
        selected.update(('app', 'cli'))
    return selected


def decide(event: str, head: str, base: str) -> set[str]:
    """Compare against the PR base or the push's previous head, with a conservative fallback."""
    if not COMMIT.fullmatch(head) or not known(head):
        return EVERYTHING
    compare, reason = comparison(event, head, base)
    if not compare:
        print(f'fast checks: {reason}', file=sys.stderr)
        return EVERYTHING
    try:
        diff = git('diff', '--name-only', '--no-renames', '-z', compare, head, '--')
    except UnicodeDecodeError:
        return EVERYTHING
    if diff.returncode:
        print('fast checks: git could not compare the two trees', file=sys.stderr)
        return EVERYTHING
    return groups(diff.stdout.rstrip('\0').split('\0') if diff.stdout else [])


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--event', choices=('pull_request', 'dev-push'), required=True)
    parser.add_argument('--head', required=True)
    parser.add_argument('--base', required=True)
    args = parser.parse_args()
    selected = decide(args.event, args.head, args.base)
    for name in (*GROUPS, 'history'):
        print(f'{name}={str(name in selected).lower()}')
    print(f'fast checks: {", ".join(sorted(selected)) or "build and lint"}', file=sys.stderr)


if __name__ == '__main__':
    main()
