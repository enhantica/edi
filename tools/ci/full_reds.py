# SPDX-License-Identifier: BSD-3-Clause
"""Scope the nightly dev failure baseline and ratchet its exact identities."""

from __future__ import annotations

import argparse
import os
import re
import subprocess
import sys
import tomllib
from datetime import UTC, date, datetime
from pathlib import Path

if __package__:
    from . import static_checks
    from .known_reds import ISSUE, NODE, PLATFORMS, KnownRed
else:
    import static_checks
    from known_reds import ISSUE, NODE, PLATFORMS, KnownRed

LIST = Path(__file__).with_name('known-reds-full.toml')
REPO_PATH = 'tools/ci/known-reds-full.toml'
KINDS = {
    'pytest',
    'runtime',
    'clang-tidy',
    'cppcheck',
    'perf',
    'display',
    'labels',
    'walkthrough',
    'notebook',
    'site',
}
CITATION = re.compile(r'[0-9a-f]{40}')
# Exact source locations distinguish separate occurrences of the same diagnostic.
# For private Crysta only the location and rule leave the runner.
DIAGNOSTIC = re.compile(
    r'(?P<file>.+?):(?P<line>\d+)(?::\d+)?: '
    r'(?P<severity>error|warning|style|performance|portability|information|note): '
    r'(?P<message>.+?) \[(?P<rule>[^\]]+)\]$'
)
CRYSTA_DIAGNOSTIC = re.compile(r'(\S+?:\d+) (\S+)$')
PERF = re.compile(r'^\[([\w.+-]+)\] (FAIL(?: [A-Z][A-Z-]+)*|PASS|ADVISORY)\b')
ANSI = re.compile(r'\x1b\[[0-?]*[ -/]*[@-~]')


def read(text: str, *, validate_expiry: bool = True) -> dict:
    """Load exact identities. A change to phase, job or platform adds an identity."""
    document = tomllib.loads(text)
    if set(document) - {'test'} or not isinstance(document.get('test', []), list):
        raise ValueError('expected [[test]] entries')
    entries = {}
    identities = set()
    required = {'nodeid', 'owner', 'reason', 'expires', 'platforms', 'job', 'kind'}
    for row in document.get('test', []):
        if not isinstance(row, dict) or set(row) - {'setup_error', 'owner_decision'} != required:
            raise ValueError(f'each entry needs {", ".join(sorted(required))}')
        node, job, kind = (row[field] for field in ('nodeid', 'job', 'kind'))
        owner, reason, expiry, platforms = (
            row[field] for field in ('owner', 'reason', 'expires', 'platforms')
        )
        phase = row.get('setup_error')
        citation = row.get('owner_decision')
        if not all(
            isinstance(value, str) and value.strip() for value in (node, job, kind, owner, reason)
        ) or ISSUE.search(reason):
            raise ValueError(f'{node!r}: give the owner and reason as plain text')
        if kind not in KINDS or len(node.splitlines()) != 1:
            raise ValueError(f'{node!r}: invalid kind or multiline identity')
        if kind in {'pytest', 'runtime'} and not NODE.fullmatch(node):
            raise ValueError(f'{node!r}: invalid pytest node')
        if phase is not None and (
            kind != 'pytest' or not isinstance(phase, str) or not phase.isidentifier()
        ):
            raise ValueError(f'{node!r}: setup_error must be a pytest exception class')
        if citation is not None and (
            not isinstance(citation, str) or not CITATION.fullmatch(citation)
        ):
            raise ValueError(f'{node!r}: owner_decision must be a full lowercase commit SHA')
        if type(expiry) is not date or (validate_expiry and expiry <= datetime.now(UTC).date()):
            raise ValueError(f'{node}: expiry {expiry} must be a future UTC date')
        if (
            not isinstance(platforms, list)
            or not platforms
            or any(platform not in PLATFORMS for platform in platforms)
            or len(platforms) != len(set(platforms))
        ):
            raise ValueError(f'{node}: give distinct runner platforms')
        for platform in platforms:
            key = job, kind, platform, node, phase
            if key[:-1] in identities:
                raise ValueError(f'duplicate identity: {key}')
            identities.add(key[:-1])
            entries[key] = KnownRed(owner, reason, expiry, tuple(platforms), phase), citation
    return entries


def active() -> bool:
    return os.environ.get('EDI_FULL_REDS') == 'true'


def selected(kind: str) -> dict[str, KnownRed]:
    """Get entries for this exact job and runner."""
    if not active():
        return {}
    job = os.environ.get('EDI_FULL_REDS_JOB') or os.environ.get('GITHUB_JOB')
    platform = os.environ.get('RUNNER_OS')
    if not job or platform not in PLATFORMS:
        raise ValueError('full reds requires a job and runner platform')
    return {
        node: entry
        for (row_job, row_kind, row_platform, node, _), (entry, _) in read(
            LIST.read_text(encoding='utf-8')
        ).items()
        if (row_job, row_kind, row_platform) == (job, kind, platform)
    }


def ratchet(current: dict, previous: dict) -> None:
    """Every new identity needs a fresh owner decision reference."""
    prior_citations = {citation for _, citation in previous.values()}
    for key in sorted(current.keys() - previous.keys(), key=repr):
        _, citation = current[key]
        if citation is None or citation in prior_citations:
            raise ValueError(f'added failure identity without a new owner decision: {key}')


def validate(base: str | None) -> None:
    current = read(LIST.read_text(encoding='utf-8'), validate_expiry=active())
    if base and base != '0' * 40:
        commit = subprocess.check_output(
            ['git', 'rev-parse', '--verify', f'{base}^{{commit}}'], text=True
        ).strip()
        paths = subprocess.check_output(
            ['git', 'ls-tree', '--name-only', commit, REPO_PATH], text=True
        )
        previous = {}
        if paths.strip() == REPO_PATH:
            previous = read(
                subprocess.check_output(['git', 'show', f'{commit}:{REPO_PATH}'], text=True),
                validate_expiry=False,
            )
        ratchet(current, previous)
        citations = {current[key][1] for key in current.keys() - previous.keys()}
        for citation in citations:
            history = subprocess.check_output(
                [
                    'git',
                    'log',
                    '-1',
                    '--format=%H',
                    '-S',
                    f'owner_decision = "{citation}"',
                    commit,
                    '--',
                    REPO_PATH,
                ],
                text=True,
            ).strip()
            if history:
                raise ValueError(f'owner decision already used in the registry: {citation}')
    print(f'Full dev known reds: {len(current)} exact job/platform identities')


def emit(known: set[str], entries: dict[str, KnownRed]) -> None:
    for node in sorted(known):
        entry = entries[node]
        print(f'KNOWN FULL RED: {node} — {entry.owner}, expires {entry.expires}: {entry.reason}')


def disposition(nodes: set[str], entries: dict[str, KnownRed]) -> tuple[set[str], set[str]]:
    return nodes & entries.keys(), nodes - entries.keys()


def analyzer_nodes(lines: list[str], workspace: str) -> set[str]:
    """Read Edi analyzer findings at normalized source or dependency paths."""

    def relative(path: str) -> str:
        path = path.replace('\\', '/')
        root = workspace.replace('\\', '/').rstrip('/') + '/'
        if root != '/' and path.casefold().startswith(root.casefold()):
            return path[len(root) :]
        if '/VC/Tools/MSVC/' in path:
            return 'MSVC/' + path.rsplit('/', 1)[-1]
        return path

    return {
        f'{relative(match["file"])}:{match["line"]} {match["severity"]} '
        f'[{match["rule"]}] {match["message"]}'
        for line in lines
        if (match := DIAGNOSTIC.fullmatch(line.strip()))
        and match['severity'] != 'note'
        and not static_checks.dependency_warning(workspace, line.strip())
    }


def crysta_analyzer_nodes(findings: list[str]) -> set[str]:
    return {
        f'{match[1]} [{match[2]}]'
        for finding in findings
        if (match := CRYSTA_DIAGNOSTIC.fullmatch(finding))
    }


def perf_nodes(lines: list[str]) -> set[str]:
    return {
        ' '.join(match.groups())
        for line in lines
        if (match := PERF.match(line.strip())) and match[2].startswith('FAIL ')
    }


def task_nodes(kind: str, lines: list[str]) -> set[str]:
    """The complete, typed failure records of each supported Edi check."""
    lines = [line.strip() for line in lines]
    if kind == 'display':
        return {
            re.sub(r':\d+: ', ': ', line.removeprefix('display_sources: '))
            for line in lines
            if line.startswith('display_sources: ')
        }
    if kind == 'labels':
        return {line for line in lines if line.startswith('build_labels: ')}
    if kind == 'walkthrough':
        return {
            line.partition('; see ')[0]
            for line in lines
            if re.match(r'^lesson-\d+\.\d+: App walkthrough (?:timed out|failed)\b', line)
        }
    if kind == 'site':
        return {line for line in lines if ': add these sidebar groups to the menu: ' in line}
    if kind == 'notebook':
        failures = [line for line in lines if line.startswith('FAILED ')]
        if len(failures) == 1 and 'RuntimeError: FitStatus.NO_STEP' in lines:
            lesson = failures[0].split(':', 1)[0].removeprefix('FAILED ')
            if f'1 notebook(s) failed: {lesson}' in lines:
                return {f'{lesson} FitStatus.NO_STEP'}
    return set()


def coverage_nodes(lines: list[str]) -> set[str]:
    """A completed pytest summary with exactly its reported failures."""
    failed = {
        line.split(' - ', 1)[0].removeprefix('FAILED ')
        for raw in lines
        if (line := raw.strip()).startswith('FAILED ')
    }
    summary = [
        line for line in lines if re.fullmatch(r'(?:=+ )?.+ in [\d.]+s(?: =+)?', line.strip())
    ]
    counts = re.findall(r'\b(\d+) failed\b', summary[-1]) if summary else []
    if (
        len(counts) != 1
        or int(counts[0]) != len(failed)
        or ' passed' not in summary[-1]
        or re.search(r'\berrors?\b', summary[-1])
        or any(
            line.lstrip().startswith(('ERROR ', 'INTERNALERROR', 'INTERRUPTED')) for line in lines
        )
    ):
        return set()
    return failed


def run_task(kind: str, command: list[str]) -> int:
    if not active():
        return subprocess.run(command, check=False).returncode
    from tempfile import TemporaryFile  # noqa: PLC0415 - only the full policy captures output

    with TemporaryFile() as log:
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as child:
            for line in child.stdout:
                log.write(line)
                sys.stdout.buffer.write(line)
                sys.stdout.buffer.flush()
            status = child.wait()
        log.seek(0)
        lines = ANSI.sub('', log.read().decode('utf-8', errors='replace')).splitlines()
    interrupted = kind != 'notebook' and any(
        re.search(r'Traceback \(|^error:', line) for line in lines
    )
    if status != 1 or interrupted:
        return status
    nodes = task_nodes(kind, lines)
    if (
        kind == 'walkthrough'
        and f'replay_plans: {len(nodes)} App walkthrough(s) failed' not in lines
    ):
        return status
    return 0 if allow(kind, nodes) else status


def allow(kind: str, nodes: set[str]) -> bool:
    entries = selected(kind)
    known, unknown = disposition(nodes, entries)
    emit(known, entries)
    return bool(known) and not unknown


def unlocated_errors(lines: list[str]) -> bool:
    """An unclassified tool failure may coexist with a registered diagnostic."""
    return any(
        re.search(r'(?:^|: )(?:fatal error|error): ', line)
        and not DIAGNOSTIC.fullmatch(line.strip())
        for line in lines
        if not line.startswith(('    ', '\t'))
    )


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    modes = parser.add_subparsers(dest='mode', required=True)
    guard = modes.add_parser('validate')
    guard.add_argument('--base')
    analyzer = modes.add_parser('analyzer')
    analyzer.add_argument('kind', choices=('clang-tidy', 'cppcheck'))
    analyzer.add_argument('log', type=Path)
    analyzer.add_argument('status', type=int)
    task = modes.add_parser('run')
    task.add_argument('kind', choices=('display', 'labels', 'walkthrough', 'notebook', 'site'))
    task.add_argument('command', nargs=argparse.REMAINDER)
    args = parser.parse_args()
    if args.mode == 'run':
        return run_task(args.kind, args.command)
    if args.mode == 'validate':
        validate(args.base)
        return 0
    if args.status != 1 or not active():
        return args.status
    lines = ANSI.sub('', args.log.read_text(encoding='utf-8', errors='replace')).splitlines()
    nodes = analyzer_nodes(lines, os.environ.get('GITHUB_WORKSPACE', str(Path.cwd())))
    return 0 if not unlocated_errors(lines) and allow(args.kind, nodes) else args.status


if __name__ == '__main__':
    try:
        sys.exit(main())
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f'full known reds: {error}')
