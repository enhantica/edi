# SPDX-License-Identifier: BSD-3-Clause
"""Put crysta's source at one commit on a CI runner and list it for the output checks.

    TOKEN=... python3 tools/ci/crysta_fetch.py SHA [--history] [--receipts FOLDER] [--site FOLDER]
                                               [--base BRANCH|SHA] [--full-history]

Fetches the commit into $RUNNER_TEMP/crysta, refuses any other, writes the lists source_lists.py
reads, proves the output filter with them and names the checkout and the lists to the later steps.
A job that publishes what another commit of edi made lists every commit edi's history has pinned
(`--history`), less the lines edi's release tags held, and those its receipts were written against
(`--receipts`) as well. A site carries the list of the commits its content was checked against and
is published with it (`--site`), so what it keeps is compared with the source that content was made
from. A comparison against another crysta commit (`--base`, the performance A/B against a released
engine) gets that commit, or that branch's head, listed too and checked out beside, in
$RUNNER_TEMP/crysta-base. A job
that reads crysta's history, such as the wheel build whose version comes from crysta's tags,
fetches every commit and tag (`--full-history`); only the listed commits are checked out. Nothing a
child process prints is passed on: it could be the source.
"""

from __future__ import annotations

import argparse
import base64
import dataclasses
import io
import json
import os
import re
import shutil
import subprocess
import sys
import urllib.request
import zipfile
from collections.abc import Iterable, Iterator
from pathlib import Path

import source_lists

ROOT = Path(__file__).resolve().parents[2]
SERVER = os.environ.get('GITHUB_SERVER_URL', 'https://github.com')
COLLECTION = 'enhantica/edi-data'
# The upstream QML and Python base the app ships unmodified, at the commit edi pins (ADR-0015).
GUI_COMPONENTS = 'easyscience/gui-components'
GUI_PIN = re.compile(r'set\(EDI_GUI_COMPONENTS_SHA ([0-9a-f]{40})\)')
SOURCE_ID = 1280139964  # crysta's private source repository, whatever its name
SITE_PINS = 'crysta-commits.json'
PIN = re.compile(rb'^CRYSTA_COMMIT *= *"([0-9a-f]{40})"', re.MULTILINE)
CATEGORY_CENSUS = 'data/category-census.json'
# A listed line has a letter, so a line without one holds none, unless an escape spells it.
MAY_QUOTE = re.compile(rb'[A-Za-z&\\]')
CENSUS_IDENTIFIER = re.compile(rb'"[A-Za-z_][A-Za-z_0-9]*",?')


class RefusedError(Exception):
    """The source cannot be fetched, proven or listed."""


def source_name() -> str:
    """The source repository's name, the organization variable CRYSTA_SOURCE."""
    name = os.environ.get('CRYSTA_SOURCE', '')
    if not re.fullmatch(r'[A-Za-z0-9_.-]+', name):
        raise RefusedError('CRYSTA_SOURCE does not name a repository')
    return name


def repository() -> str:
    """The source repository as owner/name."""
    owner = os.environ.get('GITHUB_REPOSITORY_OWNER', '')
    if not re.fullmatch(r'[A-Za-z0-9_.-]+', owner):
        raise RefusedError('GITHUB_REPOSITORY_OWNER does not name an owner')
    return f'{owner}/{source_name()}'


def prove_source(token: str) -> None:
    """Refuse unless GitHub answers for the private source itself (ADR-0148).

    An old name keeps answering after a rename and later names another repository, so the
    answer's id, visibility and full name are checked, not the name that was asked for.
    """
    api = os.environ.get('GITHUB_API_URL', 'https://api.github.com')
    if not api.startswith(('https://', 'http://')):
        raise RefusedError('GITHUB_API_URL is not a web address')
    request = urllib.request.Request(  # noqa: S310 - the scheme is checked above
        f'{api}/repos/{repository()}',
        headers={'Authorization': f'Bearer {token}', 'Accept': 'application/vnd.github+json'},
    )
    try:
        with urllib.request.urlopen(request, timeout=30) as response:  # noqa: S310
            answer = json.load(response)
    except (OSError, ValueError) as error:
        raise RefusedError(
            f'GitHub did not describe the source repository ({type(error).__name__})'
        ) from error
    got = (answer.get('id'), answer.get('private'), str(answer.get('full_name', '')).lower())
    if got != (SOURCE_ID, True, repository().lower()):
        raise RefusedError('the repository GitHub answered for is not the private crysta source')


def remove(folder: Path) -> None:
    """Remove a checkout; Git's own files are read-only, which Windows does not delete."""
    for path in folder.rglob('*') if folder.exists() else ():
        if not path.is_symlink():
            path.chmod(0o700)
    if folder.exists():
        shutil.rmtree(folder)


def git(where: Path, *args: str, stdin: bytes | None = None, **env: str) -> bytes:
    """Run git quietly; a failure names the command, never its output."""
    run = subprocess.run(
        ['git', '-C', str(where), *args],
        input=stdin,
        capture_output=True,
        check=False,
        env={**os.environ, **env},
    )
    if run.returncode:
        raise RefusedError(f'git {args[0]} exited {run.returncode}')
    return run.stdout


def credentials(token: str) -> dict[str, str]:
    """The token as a header of this process's git calls, never in a file or a URL."""
    credential = base64.b64encode(f'x-access-token:{token}'.encode()).decode()
    return {
        'GIT_CONFIG_COUNT': '1',
        'GIT_CONFIG_KEY_0': f'http.{SERVER}/.extraheader',
        'GIT_CONFIG_VALUE_0': f'AUTHORIZATION: basic {credential}',
        'GIT_TERMINAL_PROMPT': '0',
    }


def base_commit(where: Path, branch: str, token: str) -> str:
    """The commit a comparison names: itself, or the one a crysta branch is at now."""
    if re.fullmatch(r'[0-9a-f]{40}', branch):
        return branch
    if not re.fullmatch(r'[A-Za-z0-9._/-]+', branch):
        raise RefusedError('the base is not a branch name')
    out = git(
        where,
        'ls-remote',
        f'{SERVER}/{repository()}',
        f'refs/heads/{branch}',
        **credentials(token),
    )
    heads = [line.split()[0].decode() for line in out.splitlines() if line.strip()]
    if len(heads) != 1 or not re.fullmatch(r'[0-9a-f]{40}', heads[0]):
        raise RefusedError('the base branch has no single head')
    return heads[0]


def fetch(home: Path, sha: str, also: set[str], token: str, *, full: bool = False) -> None:
    """Fetch ``sha`` and check it out, the others beside it; the token stays in this process."""
    remove(home)
    home.mkdir(parents=True)
    git(home, 'init', '-q')
    wanted = [sha, *sorted(also - {sha})]
    if full:
        # As crysta's own CI checks it out: every branch as origin/*, every tag, all history.
        git(home, 'remote', 'add', 'origin', f'{SERVER}/{repository()}')
        scope = ('--tags', 'origin', '+refs/heads/*:refs/remotes/origin/*')
    else:
        scope = ('--depth', '1', f'{SERVER}/{repository()}')
    try:
        git(home, 'fetch', '-q', *scope, *wanted, **credentials(token))
    except RefusedError:  # one more try: git ends a transfer that became too slow
        git(home, 'fetch', '-q', *scope, *wanted, **credentials(token))
    git(home, 'checkout', '-q', '--detach', sha)
    if git(home, 'rev-parse', 'HEAD').decode().strip() != sha:
        raise RefusedError('the checkout is another commit')


def history(root: Path) -> set[str]:
    """Every crysta commit edi's history has pinned; a shallow checkout does not know."""
    if git(root, 'rev-parse', '--is-shallow-repository').strip() != b'false':
        raise RefusedError('the checkout has no history')
    found = set()
    for commit in git(root, 'log', '--format=%H', 'HEAD', '--', 'pixi.toml').decode().split():
        if pin := PIN.search(git(root, 'show', f'{commit}:pixi.toml')):
            found.add(pin[1].decode())
    if not found:
        raise RefusedError('the history has no pin')
    return found


def releases(root: Path) -> list[tuple[Path, str]]:
    """The commit of every edi release tag: the site still serves what each one published."""
    listed = git(root, 'tag', '--list', 'v*', '--format=%(objectname)^{commit}').decode().split()
    return [(root, commit) for commit in listed]


def receipted(folder: Path) -> set[str]:
    """The crysta commits these receipts were written against."""
    found = {json.loads(file.read_bytes())['crysta'] for file in folder.rglob('*.json')}
    if not found or not all(
        isinstance(pin, str) and re.fullmatch(r'[0-9a-f]{40}', pin) for pin in found
    ):
        raise RefusedError('a receipt names no commit')
    return found


def tree(where: Path, commit: str) -> dict[str, str]:
    """The regular files of a commit: each path and its blob id (links are not files)."""
    found = {}
    listed = git(where, 'ls-tree', '-r', '-z', commit).decode('utf-8', 'surrogateescape')
    for entry in filter(None, listed.split('\0')):
        head, path = entry.split('\t', 1)
        mode, kind, blob = head.split()
        if kind == 'blob' and mode != '120000':
            found[path] = blob
    return found


def contents(where: Path, ids: set[str]) -> Iterator[bytes]:
    """The blobs this repository holds; a sparse checkout lacks some, and none is fetched."""
    # A few hundred at a time: every release of edi together is more than a runner should hold.
    ordered = sorted(ids)
    for first in range(0, len(ordered), 256):
        asked = '\n'.join(ordered[first : first + 256]).encode()
        out = git(where, 'cat-file', '--batch', stdin=asked, GIT_NO_LAZY_FETCH='1')
        at = 0
        while at < len(out):
            end = out.index(b'\n', at)
            head = out[at:end].split()
            at = end + 1
            if head[1] != b'missing':
                yield out[at : at + int(head[2])]
                at += int(head[2]) + 1


def bare(data: bytes, *, settings: bool = False) -> set[bytes]:
    """The bare lines of a text file, and of a settings file the values of its settings too."""
    if not source_lists.is_text(data):
        return set()
    lines = {line.strip() for line in data.splitlines()}
    return lines.union(*map(source_lists.values, lines)) if settings else lines


def opened(files: Iterable[bytes]) -> Iterator[bytes]:
    """Files, and those in a zip: the collection keeps its projects so."""
    for data in files:
        yield data
        if data.startswith(b'PK') and zipfile.is_zipfile(io.BytesIO(data)):
            with zipfile.ZipFile(io.BytesIO(data)) as archive:
                yield from (archive.read(name) for name in archive.namelist())


@dataclasses.dataclass
class Lists:
    """What the output checks know, before it is written."""

    blobs: set[str]
    lines: dict[str, bytes]
    public: set[str]
    members: set[str]


def members(home: Path, sha: str, files: dict[str, str]) -> set[str]:
    """What this commit's SDK carries: the commit, a blob or line id, and the member's name."""
    found = set()
    for kind, name, *sources in source_lists.sdk_members():
        if kind == 'header' and name in files and re.fullmatch(r'include/.+\.hpp', name):
            found.add(f'{sha} {files[name]} {name}')
        elif kind == 'generated' and sources[0] in files:
            import crysta_sdk  # noqa: PLC0415 - the one member it is for

            (tracked,) = contents(home, {files[sources[0]]})
            made = source_lists.blob_id(crysta_sdk.surface(tracked))
            found.add(f'{sha} {made} {name}')
        elif kind == 'configured':
            held = {files[source] for source in sources if source in files}
            lines = set().union(*map(bare, contents(home, held)))
            known = {source_lists.line_id(line) for line in lines} - {None}
            found |= {f'{sha} {entry} {name}' for entry in known}
    # A commit without one is listed all the same.
    return found or {f'{sha} {sha} .'}


def lists(home: Path, pins: set[str], public: list[tuple[Path, str]]) -> Lists:
    """The source of these commits without what edi publishes, and that one's blob ids."""
    blobs, written, configs, censuses, carried = set(), set(), set(), set(), set()
    for sha in pins:
        files = tree(home, sha)
        blobs |= set(files.values())
        if census := files.get(CATEGORY_CENSUS):
            censuses.add(census)
        written |= {
            blob
            for path, blob in files.items()
            if path != CATEGORY_CENSUS and source_lists.written(path)
        }
        configs |= {
            blob
            for path, blob in files.items()
            if source_lists.written(path) and source_lists.settings(path)
        }
        carried |= members(home, sha, files)
    lines = set().union(*map(bare, contents(home, written - configs)))
    lines |= set().union(*(bare(data, settings=True) for data in contents(home, configs)))
    # Qt moc also emits public dictionary names as standalone quoted identifiers.
    for data in contents(home, censuses):
        lines.update(line for line in bare(data) if not CENSUS_IDENTIFIER.fullmatch(line))
    shown: dict[Path, set[str]] = {}
    for where, commit in public:
        shown.setdefault(where, set()).update(tree(where, commit).values())
    # A crysta line that edi holds only inside a longer line of its own (a lesson's code, a table
    # cell) is edi's text too, matched the way the check matches printed lines.
    within = source_lists.Source(lines)
    known: set[str] = set()
    inside: set[str] = set()
    seen: set[bytes] = set()
    for where, ids in shown.items():
        known |= ids
        for data in opened(contents(where, ids)):
            known.add(source_lists.blob_id(data))
            if not source_lists.is_text(data):
                continue
            # Measured data repeats millions of lines, most of them numbers; each is read once.
            fresh = {line for line in data.splitlines() if MAY_QUOTE.search(line)} - seen
            seen |= fresh
            for line in fresh:
                text = line.strip()
                lines -= {text, *source_lists.values(text)}
                inside.update(within.hits(line))
    listed = {
        entry: line
        for line in lines
        if (entry := source_lists.line_id(line)) and entry not in inside
    }
    if not blobs - known or not listed:
        raise RefusedError('the source lists are empty')
    return Lists(blobs - known, listed, known, carried)


def write_lists(made: Lists, folder: Path) -> dict[str, str]:
    """Write the lists beside the checkout and name them."""
    marks = {source_lists.mark_entry(line) for line in made.lines.values()}
    written = {}
    for variable, entries in (
        (source_lists.BLOBS, made.blobs),
        (source_lists.LINES, made.lines),
        (source_lists.MARKS, marks),
        (source_lists.PUBLIC, made.public),
        (source_lists.MEMBERS, made.members),
    ):
        path = folder / variable.lower().replace('_', '-')
        path.write_text('\n'.join(sorted(entries)) + '\n', encoding='utf-8')
        written[variable] = str(path)
    return written


def prove(home: Path, environment: dict[str, str], sample: bytes) -> None:
    """The filter withholds a listed line and shows an ordinary one."""
    script, quoted = (
        home.parent / 'crysta-filter-proof.sh',
        home.parent / 'crysta-filter-proof.txt',
    )
    try:
        quoted.write_bytes(sample + b'\nthe output filter is in place\n')
        script.write_text(f'cat "{quoted.as_posix()}"\n', encoding='utf-8')
        run = subprocess.run(
            [sys.executable, str(ROOT / 'tools/ci/public_log.py'), str(script)],
            env={**os.environ, **environment},
            capture_output=True,
            check=False,
        )
    finally:
        script.unlink(missing_ok=True)
        quoted.unlink(missing_ok=True)
    shown = run.stdout.split(b'\n')
    if run.returncode or sample in run.stdout or b'the output filter is in place' not in shown:
        raise RefusedError('the output filter does not withhold a source line')


def checkout(root: Path) -> list[tuple[Path, str]]:
    """The commit of edi itself; without one the lists only hold more."""
    try:
        git(root, 'rev-parse', '--verify', 'HEAD^{commit}')
    except RefusedError:
        return []
    return [(root, 'HEAD')]


def collection(home: Path) -> list[tuple[Path, str]]:
    """The public sample collection edi ships; without it the lists only hold more."""
    remove(home)
    home.mkdir(parents=True)
    try:
        git(home, 'init', '-q')
        git(home, 'remote', 'add', 'origin', f'{SERVER}/{COLLECTION}')
        git(home, 'fetch', '-q', '--depth', '1', 'origin', 'main', GIT_TERMINAL_PROMPT='0')
    except RefusedError:
        return []
    return [(home, 'FETCH_HEAD')]


def gui_components(home: Path) -> list[tuple[Path, str]]:
    """The gui-components commit the app ships; its generic lines are not crysta's."""
    pin = GUI_PIN.search((ROOT / 'cmake/EdiGuiBase.cmake').read_text(encoding='utf-8'))
    if pin is None:
        return []
    remove(home)
    home.mkdir(parents=True)
    try:
        git(home, 'init', '-q')
        git(home, 'remote', 'add', 'origin', f'{SERVER}/{GUI_COMPONENTS}')
        git(home, 'fetch', '-q', '--depth', '1', 'origin', pin[1], GIT_TERMINAL_PROMPT='0')
    except RefusedError:
        return []
    return [(home, 'FETCH_HEAD')]


def deployed(folder: Path) -> set[str]:
    """The crysta commits the site here was checked against; none before the first such record."""
    record = folder / SITE_PINS
    found = set(json.loads(record.read_bytes())) if record.is_file() else set()
    if not all(isinstance(pin, str) and re.fullmatch(r'[0-9a-f]{40}', pin) for pin in found):
        raise RefusedError('the site names no commit')
    return found


def prepare(temp: Path, args: argparse.Namespace) -> int:
    """Fetch, list and prove; name the checkout and the lists to the later steps."""
    if not re.fullmatch(r'[0-9a-f]{40}', args.sha):
        raise RefusedError('the commit is not a full id')
    prove_source(os.environ['TOKEN'])
    pins, published = {args.sha}, []
    if args.history:
        pins |= history(ROOT)
        published = releases(ROOT)
    if args.receipts:
        pins |= receipted(args.receipts)
    if args.site:
        pins |= deployed(args.site)
        (args.site / SITE_PINS).write_text(json.dumps(sorted(pins)) + '\n', encoding='utf-8')
    base = base_commit(temp, args.base, os.environ['TOKEN']) if args.base else None
    if base:
        pins.add(base)
    home = temp / 'crysta'
    fetch(home, args.sha, pins, os.environ['TOKEN'], full=args.full_history)
    public = [
        *checkout(ROOT),
        *published,
        *collection(temp / 'edi-data-published'),
        *gui_components(temp / 'gui-components-published'),
    ]
    made = lists(home, pins, public)
    environment = {
        'CRYSTA_SRC': str(home),
        'CRYSTA_LISTED_SHA': args.sha,
        **write_lists(made, temp),
    }
    if base:
        git(home, 'worktree', 'add', '-q', '--detach', str(temp / 'crysta-base'), base)
        environment |= {'CRYSTA_BASE_SRC': str(temp / 'crysta-base'), 'CRYSTA_BASE_SHA': base}
    prove(home, environment, made.lines[min(made.lines)])
    with Path(os.environ['GITHUB_ENV']).open('a', encoding='utf-8') as output:
        output.writelines(f'{name}={value}\n' for name, value in environment.items())
    return len(made.blobs)


def refused(temp: Path, reason: str) -> int:
    """Remove the source and say why, without a word of it."""
    remove(temp / 'crysta-base')
    remove(temp / 'crysta')
    print(f'crysta-fetch: REFUSED: {reason}', file=sys.stderr)
    return 1


def main() -> int:
    """Prepare the runner; on any failure the source is removed again."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('sha', nargs='?')
    parser.add_argument('--source', action='store_true', help='print the source and stop')
    parser.add_argument(
        '--prove-source',
        action='store_true',
        help='check what GitHub answers, with TOKEN, and stop',
    )
    parser.add_argument('--history', action='store_true')
    parser.add_argument('--receipts', type=Path)
    parser.add_argument('--site', type=Path)
    parser.add_argument('--base')
    parser.add_argument('--full-history', action='store_true')
    args = parser.parse_args()
    if args.source or args.prove_source:
        try:
            repository()
            if args.prove_source:
                prove_source(os.environ.get('TOKEN', ''))
            print(source_name())
        except RefusedError as error:
            print(f'crysta-fetch refused: {error}', file=sys.stderr)
            return 1
        return 0
    if not args.sha:
        parser.error('a crysta commit is required')
    temp = Path(os.environ['RUNNER_TEMP'])
    try:
        count = prepare(temp, args)
    except RefusedError as error:
        return refused(temp, str(error))
    except (OSError, KeyError, ValueError) as error:
        return refused(temp, type(error).__name__)
    print(f'crysta-fetch: {args.sha}, {count} files listed, the output filter is in place')
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
