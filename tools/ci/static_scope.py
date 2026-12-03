# SPDX-License-Identifier: BSD-3-Clause
"""Scope desktop PR analysis to modified native files and their reverse include closure."""

from __future__ import annotations

import os
import re
import subprocess
import sys
from collections import defaultdict, deque
from pathlib import Path, PurePosixPath

ROOTS = ('app', 'assistant/native', 'cli', 'core', 'lib')
SUFFIXES = {
    '.c',
    '.cc',
    '.cpp',
    '.cxx',
    '.h',
    '.hh',
    '.hpp',
    '.hxx',
    '.inl',
    '.inc',
    '.ipp',
    '.m',
    '.mm',
}
TOKENS = re.compile(
    r'R"(?P<delimiter>[^\s()\\]{0,16})\(.*?\)(?P=delimiter)"'
    r'|/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
    re.DOTALL,
)
DIRECTIVE = re.compile(r'^\s*(?:#|%:)\s*(?:include|include_next|import)\b([^\n]*)', re.MULTILINE)
INCLUDE = re.compile(r'^\s*(?:"([^"]+)"|<([^>]+)>)')


def git(*args: str) -> list[str]:
    return (
        subprocess
        .check_output(['git', *args], stderr=subprocess.DEVNULL)
        .decode('utf-8')
        .rstrip('\0')
        .split('\0')
    )


def native(name: str) -> bool:
    return Path(name).suffix in SUFFIXES and any(name.startswith(f'{root}/') for root in ROOTS)


def includes(source: str) -> list[str]:
    source = source.replace('\\\n', '')
    source = TOKENS.sub(
        lambda m: ' ' + '\n' * m[0].count('\n') if m[0][0] in '/R' else m[0], source
    )
    names = []
    for directive in DIRECTIVE.finditer(source):
        target = INCLUDE.match(directive[1])
        if target is None:
            raise ValueError('a source uses a nonliteral include')
        names.append(PurePosixPath(target[1] or target[2]).name)
    return names


def closure(changed: set[str]) -> set[str]:
    reverse: dict[str, set[str]] = defaultdict(set)
    for name in git('ls-files', '-z', '--', *ROOTS):
        if native(name):
            path = Path(name)
            if path.is_symlink():
                raise ValueError('native inputs include a symbolic link')
            for include in includes(path.read_text(encoding='utf-8')):
                reverse[include].add(name)
    pending = deque(changed)
    while pending:
        dependents = reverse[PurePosixPath(pending.popleft()).name] - changed
        changed.update(dependents)
        pending.extend(dependents)
    return changed


def affected(base: str, head: str = 'HEAD') -> tuple[set[str] | None, str]:
    """A missing or ambiguous comparison selects all compile commands."""
    if not base:
        return None, 'full cadence'
    try:
        # The PR checkout is the merge result. Compare both inputs of that exact test.
        git('merge-base', '--is-ancestor', base, head)
        changes = git('diff', '--name-status', '--no-renames', '-z', base, head, '--')
    except (subprocess.CalledProcessError, OSError, ValueError):
        return None, 'cannot prove the PR comparison'
    if changes == ['']:
        return set(), 'no changes'
    changed = set(changes[1::2])
    if set(changes[::2]) != {'M'} or not all(map(native, changed)):
        return None, 'changed paths include build inputs or added, removed or unknown files'
    try:
        selected = closure(changed)
    except (subprocess.CalledProcessError, OSError, ValueError) as error:
        return None, f'cannot prove the native input closure ({error})'
    return selected, 'modified native files and transitive include users'


def selected(root: Path, absolute_files: list[str], base: str) -> list[str]:
    scope, reason = affected(base)
    print(f'static scope: {reason}', file=sys.stderr)
    if scope is None:
        return absolute_files
    return [name for name in absolute_files if Path(name).relative_to(root).as_posix() in scope]


def main() -> None:
    root = Path.cwd()
    base = os.environ.get('EDI_STATIC_BASE', '')
    sys.stdout.reconfigure(newline='\n')
    print('\n'.join(selected(root, sys.stdin.read().splitlines(), base)))


if __name__ == '__main__':
    main()
