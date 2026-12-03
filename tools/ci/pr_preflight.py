# SPDX-License-Identifier: BSD-3-Clause
"""Run the task PR's Linux checks against a local squash candidate."""

from __future__ import annotations

import argparse
import fcntl
import os
import shlex
import subprocess
import sys
import tempfile
from dataclasses import dataclass, field
from pathlib import Path

import yaml
from app_inputs import changed, inert
from ci_shard import count, table
from crysta_inputs import decide
from pr_platforms import macos, platform_sources

ROOT = Path(__file__).resolve().parents[2]
WORKFLOW = ROOT / '.github' / 'workflows' / 'ci.yml'
NATIVE = 'Build the native code once (core-build, then edi_tests in the same tree)'
APP = 'Build the app host, the test runner and the image comparator'
REPLAY = 'Fast replay of the documentation walkthroughs'


@dataclass
class Check:
    """One local command and its workflow environment."""

    name: str
    run: str
    env: dict[str, str] = field(default_factory=dict)


def from_ci(jobs: dict, job: str, *names: str) -> list[Check]:
    """Use the workflow's actual commands for independent local checks."""
    steps = jobs[job]['steps']
    names = names or tuple(step['name'] for step in steps if 'run' in step)
    checks = []
    for name in names:
        matches = [step for step in steps if step.get('name') == name and 'run' in step]
        if len(matches) != 1 or '${{' in matches[0]['run']:
            raise ValueError(f'{job}: no unambiguous shell command for {name}')
        env = {
            key: value
            for key, value in matches[0].get('env', {}).items()
            if isinstance(value, str) and '${{' not in value
        }
        checks.append(Check(name, matches[0]['run'], env))
    return checks


def content(base: str, title: str, body: Path | None) -> Check:
    args = [
        sys.executable,
        'tools/public-release/content_check.py',
        '--base',
        base,
        '--title',
        title,
        '--squash',
        '--no-commits',
    ]
    if body is not None:
        args += ['--body-file', str(body)]
    return Check('Public content of the squash candidate', shlex.join(args))


def app_checks(jobs: dict, shards: int) -> list[Check]:
    checks = [
        *from_ci(jobs, 'build-linux', 'Check QML against the generated modules'),
        *from_ci(jobs, 'test-linux', 'Fetch the tiny speech model for the voice input tests'),
        *from_ci(jobs, 'test-linux', 'Check assistant edits, controls and runtime lifetime'),
        *from_ci(jobs, 'test-linux', "Native wiring vectors on this run's test runner"),
        *from_ci(
            jobs, 'test-linux', 'Voice input recogniser, request owner and Unicode install path'
        ),
        *from_ci(
            jobs,
            'test-linux',
            'Voice input journey in the app (tests/system/app/test_assistant_voice_input.py)',
        ),
        *from_ci(jobs, 'test-linux', "Check that the bundled fonts cover the app's authored text"),
        *from_ci(jobs, 'test-linux', 'qmlformat changes nothing', REPLAY),
        *from_ci(jobs, 'moc-linux', "Generate the platform's moc files"),
        Check(
            'Clang syntax for changed translation units',
            'pixi run -e cpp-lint python tools/ci/pr_syntax.py "$EDI_STATIC_BASE"',
        ),
    ]
    analyzers = from_ci(
        jobs,
        'static-linux',
        'clang-tidy with the Clang Static Analyzer (zero findings)',
        'cppcheck (zero findings)',
    )
    for part in range(1, shards + 1):
        checks.extend(
            Check(
                f'{step.name}, part {part}/{shards}',
                step.run,
                {
                    **step.env,
                    'STATIC_PART': f'{part}/{shards}',
                },
            )
            for step in analyzers
        )
    return checks


def plan(base: str, title: str, body: Path | None) -> tuple[dict[str, list[Check]], list[str]]:
    jobs = yaml.safe_load(WORKFLOW.read_text(encoding='utf-8'))['jobs']
    paths = changed(base, 'HEAD', no_renames=True)
    enabled = any(not inert(path) for path in paths)
    groups = {
        'offline': [content(base, title, body), *from_ci(jobs, 'lint')],
        'native build': from_ci(jobs, 'build-linux', NATIVE),
        'native checks': [
            *from_ci(
                jobs,
                'test-linux',
                'C++ unit tests',
                'Standalone and Python fit output agree',
                'The crysta consumer proof',
                'Python surface, CLI vocabulary and label registry checks',
                'Tests (declared group, C++ unit, unit and integration)',
                'Execute the CLI projects through python -m edi fit',
                'Run all CLI lessons and their declared result checks',
            ),
            *from_ci(jobs, 'audit', 'Runtime-manifest equality audit'),
        ],
        'app build': from_ci(jobs, 'build-linux', APP) if enabled else [],
        'app checks': app_checks(jobs, count(table(), 'Linux')) if enabled else [],
    }
    hosted = [
        'Hosted artifact transfer and reuse, aggregate reports, branch protection and CI verdict',
        'WebAssembly build and browser witnesses when the workflow path filter selects them',
        'Nightly and release-only system, documentation and platform coverage',
    ]
    if macos(paths) or platform_sources(base, 'HEAD', paths):
        hosted.append('macOS SDK, app, static and test shards selected by the task PR')
    head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()
    if decide('pull_request', head, base)[0]:
        hosted.append('Crysta qualification for changed SDK or consumer inputs')
    if not enabled:
        hosted.append('App input receipt: the PR app checks are skipped on unchanged inputs')
    return groups, hosted


def execute(groups: dict[str, list[Check]], base: str) -> int:
    with tempfile.TemporaryDirectory(prefix='edi-preflight-') as scratch:
        env = {
            **os.environ,
            'GITHUB_WORKSPACE': str(ROOT),
            'GITHUB_EVENT_NAME': 'pull_request',
            'RUNNER_TEMP': scratch,
            'APP_PLATFORM': 'Linux',
            'EDI_WERROR': 'ON',
            'EDI_STATIC_BASE': base,
            'EDI_TIDY_JOBS': '4',
            'EDI_CPPCHECK_JOBS': '4',
            'EDI_TEST_SHARD': '',
            'EDI_RUN_NIGHTLY_ONLY': 'false',
            'EDI_RUN_WEEKLY_ONLY': 'false',
            'EDI_APP_TEST_RUNNER': str(ROOT / 'build' / 'app' / 'app' / 'edi_app_tests'),
            'REUSED': 'false',
            'CMAKE_BUILD_PARALLEL_LEVEL': '4',
            'PIXI_LOCKED': 'true',
        }
        failed, blocked = [], False
        for group, checks in groups.items():
            if blocked and group != 'offline':
                print(f'SKIP {group} because its build failed', flush=True)
                continue
            for check in checks:
                print(f'RUN {check.name}', flush=True)
                effective = {**env, **check.env}
                status = subprocess.run(
                    ['bash', '--noprofile', '--norc', '-eo', 'pipefail', '-c', check.run],
                    env=effective,
                    check=False,
                ).returncode
                if status:
                    failed.append(check.name)
                    blocked = group in {'native build', 'app build'}
        for name in failed:
            print(f'FAIL {name}', file=sys.stderr)
        return int(bool(failed))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--base', required=True, help='the exact dev base of the candidate')
    parser.add_argument('--title', required=True, help='the proposed squash title')
    parser.add_argument('--body-file', type=Path)
    parser.add_argument(
        '--plan', action='store_true', help='print the selected checks without running them'
    )
    args = parser.parse_args()
    os.chdir(ROOT)
    base = subprocess.check_output(
        ['git', 'rev-parse', '--verify', f'{args.base}^{{commit}}'], text=True
    ).strip()
    subprocess.run(['git', 'merge-base', '--is-ancestor', base, 'HEAD'], check=True)
    groups, hosted = plan(base, args.title, args.body_file)
    for check in hosted:
        print(f'HOSTED {check}', flush=True)
    if args.plan:
        for checks in groups.values():
            for check in checks:
                print(f'LOCAL {check.name}')
        return 0
    if sys.platform != 'linux':
        parser.error('the local PR preflight requires Linux')
    statuses = subprocess.check_output([
        'git',
        'status',
        '--porcelain',
        '--untracked-files=normal',
    ])
    if statuses:
        parser.error('run the preflight on a clean squash candidate')
    lock = Path.home() / 'runs' / '.local-build.lock'
    lock.parent.mkdir(parents=True, exist_ok=True)
    with lock.open('a', encoding='utf-8') as lease:
        fcntl.flock(lease, fcntl.LOCK_EX)
        return execute(groups, base)


if __name__ == '__main__':
    sys.exit(main())
