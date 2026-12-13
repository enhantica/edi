# SPDX-License-Identifier: BSD-3-Clause
"""Check a change against the public-content rules: its files, commit messages and pull request.

    python tools/public-release/content_check.py --base SHA|root [--head SHA]
        [--title TEXT] [--body-file PATH] [--squash [--no-commits]]

`--base root` (or GitHub's all-zero base) checks every file and every commit up to --head: a
repository's first push.

edi is public, or about to be, so everything a change adds must be fit to publish. This runs in CI
on every push and pull request (`.github/workflows/content.yml`) and exits 1 naming each problem.

Files: every version a commit in the range writes, as git stores it, even one a later commit
deletes or cleans (a symlink's version is its target):
- no credential (`scan.py`'s rules);
- every file and archive member is held as `scan.py` holds a member: no personal or run path, no
  private citation, and a process reference only inside the name of a test, in tests as anywhere;
- nothing the scrub (`scrub.py`) would still rewrite.

Commit messages (each commit in the range) and the pull request's title and body:
- a subject or title of at most 72 characters, and a short body;
- no credential, no task, issue or hub ids, no personal or run paths, no private citations;
- no attribution lines (`Co-Authored-By:`, `Signed-off-by:`, "Generated with", and the like).

`--squash --no-commits` is for the release pull request from dev to main: it is merged as one
squash commit, so none of dev's commits reach main: only the files the squash changes, as they
are at --head, and the squash message (the pull request's title and body) are checked.
"""

from __future__ import annotations

import argparse
import re
import subprocess
import sys
from collections.abc import Iterator
from itertools import batched, chain
from operator import itemgetter
from os import fsdecode
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import scan  # the sibling modules, importable from any working directory
import scrub
from patterns import RESIDUE

SUBJECT_LIMIT = 72
BODY_LIMIT = 800  # a commit body of a few sentences
PR_BODY_LIMIT = 1500  # a pull request's summary
ATTRIBUTION = re.compile(
    r'(?im)^\s*(?:co-authored-by|signed-off-by|claude-session)\s*:|generated with|\N{ROBOT FACE}'
)


def _git(*args: str) -> str:
    result = subprocess.run(['git', *args], capture_output=True, text=True, check=False)
    if result.returncode:
        sys.exit(f'content check: git {" ".join(args)} failed: {result.stderr.strip()[:300]}')
    return result.stdout


def _git_fields(*args: str, separator: bytes = b'\0') -> Iterator[bytes]:
    """Read delimited Git output incrementally, buffering at most a chunk and one field."""
    with subprocess.Popen(['git', *args], stdout=subprocess.PIPE) as git:
        assert git.stdout is not None  # noqa: S101 - stdout was opened as a pipe
        pending = b''
        while chunk := git.stdout.read1(65536):
            *fields, pending = (pending + chunk).split(separator)
            yield from fields
        if git.wait():
            sys.exit(f'content check: git {" ".join(args)} failed (exit {git.returncode})')


def text_problems(where: str, text: str, *, first_limit: int, rest_limit: int) -> list[str]:
    """The public-rule problems of one message: a first line, then a body."""
    first, _, rest = text.strip().partition('\n')
    secrets = [rule for rule, rx in scan.CREDENTIALS.items() if rx.search(text)]
    problems = [f'{where}: {rule} (not shown)' for rule in secrets]
    if len(first) > first_limit:
        problems.append(f'{where}: the first line is {len(first)} characters, over {first_limit}')
    if len(rest.strip()) > rest_limit:
        problems.append(f'{where}: the body is {len(rest.strip())} characters, over {rest_limit}')
    problems.extend(
        f'{where}: {cls}: {"(not shown)" if secrets else line.strip()[:120]}'
        for cls, rx in RESIDUE.items()
        for line in text.splitlines()
        if rx.search(line)
    )
    if ATTRIBUTION.search(text):
        problems.append(f'{where}: an attribution line')
    return problems


def commit_problems(base: str, head: str) -> list[str]:
    """Each commit message in ``base..head`` against the public rules."""
    problems = []
    span = head if base == 'root' else f'{base}..{head}'
    for rev in _git_fields('rev-list', '--reverse', span, separator=b'\n'):
        sha = rev.decode('ascii')
        message = _git('log', '-1', '--format=%B', sha)
        problems += text_problems(
            f'commit {sha[:12]}', message, first_limit=SUBJECT_LIMIT, rest_limit=BODY_LIMIT
        )
    return problems


def _diff_versions(*args: str) -> Iterator[tuple[str, bytes]]:
    fields = _git_fields('diff-tree', '-r', '--no-renames', '-z', *args)
    for meta, path in batched(fields, 2, strict=True):
        _, mode, _, blob, status = meta.split()
        if status != b'D' and mode != b'160000':  # submodule commits carry no file content
            yield fsdecode(path), blob


def _versions(base: str, head: str) -> Iterator[tuple[str, bytes]]:
    """``(path, blob)`` for each file version a commit in ``base..head`` writes."""
    span = head if base == 'root' else f'{base}..{head}'
    for sha in _git_fields('rev-list', span, separator=b'\n'):
        # A merge is compared with each parent, so what it brings in is read as well.
        yield from _diff_versions('-m', '--root', '--no-commit-id', sha.decode('ascii'))


def _squash_versions(base: str, head: str) -> Iterator[tuple[str, bytes]]:
    """``(path, blob)`` for each file a squash of ``base..head`` adds or changes, at ``head``."""
    if base != 'root':
        yield from _diff_versions(base, head)
        return
    for entry in _git_fields('ls-tree', '-r', '-z', '--full-tree', head):
        meta, path = entry.split(b'\t', 1)
        mode, _, blob = meta.split()
        if mode != b'160000':
            yield fsdecode(path), blob


def _read_blob(batch: subprocess.Popen[bytes], sha: bytes) -> bytes:
    """Request one blob from the batch process and consume its framed response."""
    assert batch.stdin is not None and batch.stdout is not None  # noqa: S101 - both are pipes
    batch.stdin.write(sha + b'\n')
    batch.stdin.flush()
    header = batch.stdout.readline().split()
    if len(header) != 3 or header[:2] != [sha, b'blob']:
        sys.exit(f'content check: git cat-file could not read blob {sha.decode("ascii")}')
    size = int(header[2])
    data = batch.stdout.read(size)
    if len(data) != size or batch.stdout.read(1) != b'\n':
        sys.exit(f'content check: git cat-file truncated blob {sha.decode("ascii")}')
    return data


def file_problems(base: str, head: str, *, squash: bool = False) -> list[str]:
    """Every file version written in ``base..head`` against the public rules.

    With ``squash``, only the files the squash changes, as they are at ``head``.
    """
    versions = _squash_versions(base, head) if squash else _versions(base, head)
    # Keep path and order metadata only. One blob can occur at several paths, where archive
    # detection and scrub rules can differ. The first occurrence of each path sets output order.
    by_blob: dict[bytes, dict[str, int]] = {}
    for position, (rel, sha) in enumerate(versions):
        by_blob.setdefault(sha, {}).setdefault(rel, position)

    credentials, members, rewrites = [], [], []
    unreadable: tuple[int, str] | None = None
    reuse = scan.EntryCache()
    with subprocess.Popen(
        ['git', 'cat-file', '--batch'], stdin=subprocess.PIPE, stdout=subprocess.PIPE
    ) as batch:
        for sha, paths in by_blob.items():
            # Preserve the first unreadable archive in commit order, even across blob groups.
            if unreadable is not None and next(iter(paths.values())) >= unreadable[0]:
                break
            data = _read_blob(batch, sha)
            for rel, position in paths.items():
                if unreadable is not None and position >= unreadable[0]:
                    break
                try:
                    report = scan.judge(((rel, data),), strict=_every, reuse=reuse)
                except scan.UnreadableArchiveError as err:
                    unreadable = (position, f'{err}: an archive that cannot be read')
                    break
                credentials.extend(
                    (position, f'{p}:{n}: {rule}') for p, n, rule in report.credentials
                )
                members.extend((position, f'{p}:{n}: {cls}') for p, n, cls in report.members)
                if _scrub_rewrites(rel, data):
                    rewrites.append((
                        position,
                        f'{rel}: the scrub would rewrite it (tools/public-release/scrub.py)',
                    ))
            del data
    if batch.returncode:
        sys.exit(f'content check: git cat-file failed (exit {batch.returncode})')
    if unreadable is not None:
        return [unreadable[1]]
    for findings in (credentials, members, rewrites):
        findings.sort(key=itemgetter(0))
    return list(dict.fromkeys(problem for _, problem in chain(credentials, members, rewrites)))


def _every(_name: str) -> bool:
    return True


def _scrub_rewrites(rel: str, data: bytes) -> bool:
    if not _scrubbed(rel):
        return False
    try:
        text = data.decode('utf-8')
    except UnicodeDecodeError:
        return False
    return scrub.scrub_text(text, rel) != text


def _scrubbed(rel: str) -> bool:
    """Whether the scrub reads the file at ``rel`` when it makes the released tree."""
    skipped = rel.startswith(scrub.HIDDEN_TIERS) or rel in scrub.SKIP_FILES
    skipped = skipped or any(rel.startswith(d) or f'/{d}' in rel for d in scrub.SKIP_DIRS)
    return not (skipped or rel.startswith(scrub.PINNED) or scrub.PINNED_PROJECT.match(rel))


def main(argv: list[str] | None = None) -> int:
    """Command line: check one change; exit 1 on any problem."""
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--base', required=True, help='the commit the change starts from')
    parser.add_argument('--head', default='HEAD', help="the change's last commit (default HEAD)")
    parser.add_argument('--title', help="the pull request's title")
    parser.add_argument('--body-file', type=Path, help="a file holding the pull request's body")
    parser.add_argument(
        '--squash',
        action='store_true',
        help='the title and body are also the squash commit sent to main: check them as a commit',
    )
    parser.add_argument(
        '--no-commits',
        action='store_true',
        help="check the squash alone: the files it changes as at --head, not the range's commit "
        'messages or earlier file versions, none of which reaches main',
    )
    args = parser.parse_args(argv)
    if args.no_commits and not (args.squash and args.title is not None):
        parser.error('--no-commits needs --squash and --title: the squash message must be checked')
    if set(args.base) == {'0'}:
        args.base = 'root'
    problems = file_problems(args.base, args.head, squash=args.no_commits)
    if not args.no_commits:
        problems += commit_problems(args.base, args.head)
    if args.title is not None:
        body = args.body_file.read_text(encoding='utf-8') if args.body_file else ''
        problems += text_problems(
            'pull request',
            f'{args.title}\n{body}',
            first_limit=SUBJECT_LIMIT,
            rest_limit=PR_BODY_LIMIT,
        )
        if args.squash:
            problems += text_problems(
                'squash commit',
                f'{args.title}\n{body}',
                first_limit=SUBJECT_LIMIT,
                rest_limit=BODY_LIMIT,
            )
    for problem in problems:
        print(f'content check: {problem}')
    print(f'content check: {len(problems)} problem(s)', file=sys.stderr)
    return 1 if problems else 0


if __name__ == '__main__':
    sys.exit(main())
