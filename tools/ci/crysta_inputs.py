# SPDX-License-Identifier: BSD-3-Clause
"""Which commit an event compares with, and what differs (fast_inputs, macos_ci)."""

from __future__ import annotations

import re
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
COMMIT = re.compile(r'[0-9a-f]{40}')


class RefusedError(Exception):
    """The checkout cannot answer."""


def covers(entries: list[str], path: str) -> bool:
    """Whether a repository path is listed, itself or in a listed folder."""
    return any(path == entry or path.startswith(f'{entry}/') for entry in entries)


def git(*args: str, stdin: str | None = None) -> subprocess.CompletedProcess:
    return subprocess.run(
        ['git', '-C', str(ROOT), *args],
        input=stdin,
        capture_output=True,
        text=True,
        check=False,
    )


def known(commit: str) -> bool:
    """Whether the checkout holds this commit."""
    return git('cat-file', '-e', f'{commit}^{{commit}}').returncode == 0


def object_ids(commit: str, entries: list[str]) -> list[str]:
    """Each entry's object id at a commit, or `missing`."""
    asked = ''.join(f'{commit}:{entry}\n' for entry in entries)
    run = git('cat-file', '--batch-check=%(objectname)', stdin=asked)
    found = run.stdout.splitlines()
    if run.returncode or len(found) != len(entries):
        raise RefusedError(f'git cat-file exited {run.returncode}')
    return ['missing' if line.endswith(' missing') else line for line in found]


def comparison(event: str, head: str, base: str) -> tuple[str, str]:
    """The commit this event compares with, or none and why."""
    if event == 'push':
        parent = git('rev-parse', '--verify', '--quiet', f'{head}^1^{{commit}}').stdout.strip()
        if COMMIT.fullmatch(parent):
            return parent, ''
        return '', 'the first parent of the head is not in the checkout'
    if event not in {'pull_request', 'dev-push'}:
        return '', f'a {event} run always runs them'
    if not COMMIT.fullmatch(base) or not known(base):
        reason = f'the base {base!r} is not a commit of the checkout'
    elif git('merge-base', '--is-ancestor', base, head).returncode:
        reason = f'the base {base} is not an ancestor of the head'
    else:
        return base, ''
    return '', reason
