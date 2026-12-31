"""development hub  units 8/10 adapted under  D5/ADR-0017.

The prior  harness virtualizes compilation only. Expected selected commits
are prescribed independently by a branch ref response and a main ref, never by the resolver.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_commands import COMMANDS, assert_no_swallowed_refusal
from tests.fixtures.native_process import environment_bash


class RemoteFixture:
    """Independent Git heads; no numerical extension or retired float build harness."""

    def __init__(self, root):
        self.root = root
        self.edi = root / 'edi'
        self.sibling = root / 'sibling'
        self.edi.mkdir(parents=True)
        self.sibling.mkdir()
        self.git = shutil.which('git')
        assert self.git, ' source identity fixture requires real local Git'
        self._git('init', '-q')
        file = self.sibling / 'source.txt'
        file.write_text('independent source A\n')
        self._git('add', 'source.txt')
        self._git('commit', '-qm', 'Source A')
        self._git('branch', '-M', 'main')
        self.first = self._git('rev-parse', 'HEAD').strip()
        file.write_text('independent source B\n')
        self._git('add', 'source.txt')
        self._git('commit', '-qm', 'Source B')
        self.second = self._git('rev-parse', 'HEAD').strip()
        (root / 'bin').mkdir()
        (root / 'scratch').mkdir()
        self.env = {
            k: v
            for k, v in os.environ.items()
            if not k.startswith((
                'HUB_',
                'RELAY_',
                'GIT_',
                'CRYSTA_',
                'GITHUB_',
                'GH_',
                'EDI_',
                'RUNNER_',
            ))
        }
        self.env.update(
            PATH=str(root / 'bin') + ':' + str(Path(sys.executable).parent) + ':' + os.defpath,
            FLOAT_TEST_ROOT=str(root),
            TMPDIR=str(root / 'scratch'),
            FLOAT_TEST_GIT=self.git,
        )

    def _git(self, *args):
        return subprocess.check_output(
            [
                self.git,
                '-C',
                str(self.sibling),
                '-c',
                'user.name=Fixture',
                '-c',
                'user.email=fixture@example.invalid',
                *args,
            ],
            text=True,
        )

    def run(self, script, *args, timeout=2):
        result = subprocess.run(
            [environment_bash(), str(self.edi / 'tools/ci' / script), *args],
            cwd=self.edi,
            env=self.env,
            capture_output=True,
            text=True,
            check=False,
            timeout=timeout,
        )

        assert_no_swallowed_refusal(self.edi.parent, result.returncode == 0)
        return result


PRELUDE = (
    COMMANDS
    + r"""import json, os, sys, subprocess
from pathlib import Path

root = Path(os.environ['FLOAT_TEST_ROOT'])
state = json.loads((root / 'ci-state.json').read_text())
args = sys.argv[1:]
name = Path(sys.argv[0]).name
if name == 'sleep':
    if args not in (['5'], ['15']):
        command_refuse('unsupported grant or remote operation')
    with (root / 'backoffs').open('a') as f:
        f.write(' '.join(args) + '\n')
    sys.exit(0)
if name == 'gh':
    command_refuse('unsupported grant or remote operation')
if name == 'curl':
    args = admit_curl(args)
    urls = [x for x in args if x.startswith('https://')]
    method = args[args.index('-X') + 1] if '-X' in args else 'GET'
    if (
        urls != ['https://api.github.com/installation/repositories']
        or method != 'GET'
        or any(x in args for x in ('--data', '-d', '-I', '--head', '--request'))
    ):
        command_refuse('unsupported grant or remote operation')
    if 'Authorization: Bearer fixture-token-not-a-secret' not in args:
        command_refuse('unsupported grant or remote operation')
    with (root / 'grants').open('a') as f:
        f.write(json.dumps(args) + '\n')
    emit_curl(
        json.dumps({
            'total_count': 1,
            'repositories': [{'full_name': 'enhantica/crysta'}],
        }).encode()
    )
    sys.exit(0)
if name != 'git':
    command_refuse('unsupported grant or remote operation')
with (root / 'all-git').open('a') as f:
    f.write(json.dumps(args) + '\n')
server = os.environ['GITHUB_SERVER_URL']
remote = f'{server}/enhantica/crysta'
if args == ['-C', str(root / 'edi'), 'ls-remote', remote, 'refs/heads/main']:
    operation = 'ls-remote'
elif args == ['-C', str(root / 'fetched-source'), 'fetch', '-q', '--depth', '1',
              remote, state['pin']]:
    operation = 'fetch'
elif args == ['-C', str(root / 'fetched-source'), 'init', '-q']:
    sys.exit(subprocess.run([os.environ['FLOAT_TEST_GIT'], *args], check=False).returncode)
else:
    command_refuse('unsupported source operation')
if os.environ.get('GIT_CONFIG_KEY_0') != f'http.{server}/.extraheader':
    command_refuse('source access requires the scoped authentication header')
journal = root / 'attempts'
attempts = journal.read_text().splitlines() if journal.exists() else []
with journal.open('a') as f:
    f.write(operation + '\n')
if attempts.count(operation) < state['failures']:
    print('fixture-token-not-a-secret: repository not found', file=sys.stderr)
    sys.exit(128)
if operation == 'ls-remote':
    print(state['pin'] + '\trefs/heads/main')
    sys.exit(0)
args[-2] = str(root / 'sibling')
sys.exit(subprocess.run([os.environ['FLOAT_TEST_GIT'], *args], check=False).returncode)
"""
)


def harness(tmp_path, *, lookup='none', probe='readable', operation='ls-remote', failures=0):
    build = RemoteFixture(tmp_path)
    # Preserve new CI helper dependencies when production factors the resolver.
    shutil.copytree(
        Path(__file__).resolve().parents[3] / 'tools/ci',
        build.edi / 'tools/ci',
        dirs_exist_ok=True,
    )
    state = {
        'lookup': lookup,
        'probe': probe,
        'operation': operation,
        'failures': failures,
        'branch': build.second,
        'pin': build.second if lookup == 'present' or operation == 'fetch' else build.first,
    }
    (tmp_path / 'ci-state.json').write_text(json.dumps(state))
    (build.edi / 'pixi.toml').write_text(
        '[activation.env]\nCRYSTA_COMMIT = "'
        + state['pin']
        + '"\n'
        + ''.join(
            '[target.'
            + platform
            + '.activation.env]\nCRYSTA_SDK_TAG = "build-'
            + state['pin']
            + '"\nCRYSTA_SDK_SHA256 = "'
            + '7' * 64
            + '"\n'
            for platform in ('linux-64', 'osx-arm64')
        )
    )
    for name in ('git', 'gh', 'curl', 'sleep', 'cmake', 'ninja', 'make', 'cc', 'c++'):
        executable = tmp_path / 'bin' / name
        executable.write_text(f'#!{sys.executable}\n' + PRELUDE, newline='\n')
        executable.chmod(0o755)
    build.env.update({
        'CI': 'true',
        'GITHUB_ACTIONS': 'true',
        'GITHUB_EVENT_NAME': 'pull_request',
        'GITHUB_HEAD_REF': 'paired-topic',
        'GITHUB_REF_NAME': '74/merge',
        'GITHUB_REPOSITORY': 'enhantica/edi',
        'GITHUB_REPOSITORY_OWNER': 'enhantica',
        'GITHUB_SERVER_URL': 'https://git.example.invalid',
        'CRYSTA_SOURCE': 'crysta',
        'GITHUB_TOKEN': 'fixture-token-not-a-secret',
        'GH_TOKEN': 'fixture-token-not-a-secret',
    })
    event = tmp_path / 'event.json'
    event.write_text(json.dumps({'pull_request': {'head': {'ref': 'paired-topic'}}}))
    build.env['GITHUB_EVENT_PATH'] = str(event)
    return build


def lines(path):
    return path.read_text().splitlines() if path.exists() else []


def assert_local_pin(build, expected):
    outcome = build.run('crysta-source.sh')
    assert outcome.returncode == 0 and outcome.stdout.strip() == expected, (
        'The source selector must emit exactly the locally declared commit'
    )
    assert not lines(build.root / 'all-git') and not lines(build.root / 'gh-calls'), (
        'Selecting an explicit pin must make no remote currency observation'
    )
    assert not (build.edi / 'build/crysta-prefix/.crysta-sha').exists(), (
        'Selecting a pin must compile and install no source'
    )
    return outcome


@pytest.mark.parametrize('lookup', ['present', 'none', 'error'])
def test_ci_pairing_retains_the_pin_and_refuses_lookup_errors(tmp_path, lookup):
    build = harness(tmp_path, lookup=lookup)
    expected = build.second if lookup == 'present' else build.first
    build.env['CRYSTA_COMMIT'] = build.first if expected == build.second else build.second
    output = tmp_path / 'actions-output'
    build.env['GITHUB_OUTPUT'] = str(output)
    assert_local_pin(build, expected)
    assert output.read_text() == f'sha={expected}\n', (
        'The Actions output must forward the same declared pin as the command'
    )


@pytest.mark.parametrize(
    'lookup', ['present', 'none', 'ambiguous', 'bad-sha', 'error', 'token-error', 'token-line']
)
def test_branch_redirect_messages_preserve_answer_validation_and_hide_credentials(
    tmp_path, lookup
):
    build = harness(tmp_path, lookup=lookup)
    state_path = tmp_path / 'ci-state.json'
    state = json.loads(state_path.read_text())
    state['redirect'] = True
    state_path.write_text(json.dumps(state))
    outcome = assert_local_pin(build, build.second if lookup == 'present' else build.first)
    assert not outcome.stderr, 'Unconsulted remote responses must never enter pin diagnostics'


@pytest.mark.parametrize('probe', ['denied', 'wrong-repo', 'malformed'])
def test_ci_unreadable_crysta_branch_refuses_before_main(tmp_path, probe):
    build = harness(tmp_path, lookup='inaccessible', probe=probe)
    assert_local_pin(build, build.first)
    (build.edi / 'pixi.toml').write_text('[activation.env]\n')
    outcome = build.run('crysta-source.sh')
    assert outcome.returncode != 0 and 'pins no crysta commit' in outcome.stderr, (
        'A missing declared pin must fail locally before any remote branch could be considered'
    )
    assert not lines(tmp_path / 'all-git'), 'A missing pin must never initiate a branch lookup'


@pytest.mark.parametrize('lookup', ['ambiguous', 'wrong-ref', 'noncommit', 'bad-sha'])
def test_ci_branch_lookup_refuses_ambiguous_or_invalid_refs(tmp_path, lookup):
    build = harness(tmp_path, lookup=lookup)
    assert_local_pin(build, build.first)
    (build.edi / 'pixi.toml').write_text('[activation.env]\nCRYSTA_COMMIT = "abc123"\n')
    outcome = build.run('crysta-source.sh')
    assert outcome.returncode != 0 and 'pins no crysta commit' in outcome.stderr, (
        'A short pin must fail before any invalid ref could select the source'
    )
    assert not lines(tmp_path / 'all-git'), 'An invalid pin must never initiate a branch lookup'


def test_extra_branch_lookup_counterfactual_turns_pairing_gate_red(tmp_path):
    build = harness(tmp_path, lookup='present')
    assert_local_pin(build, build.second)
    script = build.edi / 'tools/ci/crysta-source.sh'
    original = script.read_text()
    script.write_text(
        original.replace(
            'set -euo pipefail', 'set -euo pipefail\ngit ls-remote unexpected main || true'
        )
    )
    with pytest.raises(AssertionError, match='unsupported command form'):
        assert_local_pin(build, build.second)


@pytest.mark.parametrize('operation', ['ls-remote', 'fetch'])
@pytest.mark.parametrize('failures', [2, 99])
@pytest.mark.parametrize('sibling', ['exact', 'absent', 'main-only'])
def test_auth_retry_is_bounded_and_exhaustion_never_substitutes_a_sibling(
    tmp_path, operation, failures, sibling
):
    build = harness(tmp_path, lookup='present', operation=operation, failures=failures)
    main_only = tmp_path / 'main-only'
    if sibling == 'main-only':
        subprocess.run([build.git, 'init', '-q', str(main_only)], check=True)
        subprocess.run(
            [
                build.git,
                '-C',
                str(main_only),
                'fetch',
                '-q',
                '--depth=1',
                str(build.sibling),
                build.first,
            ],
            check=True,
        )
    sibling_ref = {'exact': build.sibling, 'absent': tmp_path / 'missing', 'main-only': main_only}
    build.env['CRYSTA_SRC'] = str(sibling_ref[sibling])
    build.env['CRYSTA_COMMIT'] = build.first
    assert_local_pin(build, build.second)
    script = (
        'import sys; from pathlib import Path; import crysta_fetch as fetch; '
        'operation, pin, token = sys.argv[1:]; '
        'root = Path.cwd(); '
        'fetch.base_commit(root, "main", token) if operation == "ls-remote" else '
        'fetch.fetch(root.parent / "fetched-source", pin, set(), token)'
    )
    outcome = subprocess.run(
        [sys.executable, '-c', script, operation, build.second, 'fixture-token-not-a-secret'],
        cwd=build.edi,
        env={**build.env, 'PYTHONPATH': str(build.edi / 'tools/ci')},
        capture_output=True,
        text=True,
        check=False,
        timeout=3,
    )
    assert outcome.returncode != 0 and f'git {operation} exited 128' in outcome.stderr, (
        'The source fetch propagates a refusal even when a sibling could supply the pin'
    )
    attempts = 2 if operation == 'fetch' else 1
    assert lines(tmp_path / 'attempts') == [operation] * attempts, (
        'A fetch retries its exact addressed operation once, and a lookup never retries'
    )
    assert 'fixture-token-not-a-secret' not in outcome.stderr + outcome.stdout, (
        'The remote failure must never expose its credential'
    )
    assert not (tmp_path / 'fetched-source' / 'source.txt').exists(), (
        'A failed source fetch never substitutes a sibling checkout'
    )


@pytest.mark.parametrize(
    'defect',
    [
        'resource',
        'operation',
        'attached-method',
        'long-method',
        'attached-data',
        'attached-form',
        'unknown-option',
    ],
)
def test_sdk_token_grant_route_refuses_another_resource_or_operation(tmp_path, defect):
    build = harness(tmp_path)
    command = [
        str(tmp_path / 'bin/curl'),
        '-fsS',
        '-H',
        'Authorization: Bearer fixture-token-not-a-secret',
        '-H',
        'Accept: application/vnd.github+json',
        'https://api.github.com/installation/repositories',
    ]
    control = subprocess.run(
        command, env=build.env, capture_output=True, text=True, check=False, timeout=2
    )
    assert control.returncode == 0, ' token-grant route must first admit its exact addressed GET'
    mutant = (
        command[:-1] + ['https://api.github.com/repos/other/crysta']
        if defect == 'resource'
        else command
        + {
            'operation': ['-X', 'POST'],
            'attached-method': ['-XPOST'],
            'long-method': ['--request=POST'],
            'attached-data': ['-dBODY'],
            'attached-form': ['-FBODY'],
            'unknown-option': ['--unlisted-form'],
        }[defect]
    )
    bad = subprocess.run(
        mutant, env=build.env, capture_output=True, text=True, check=False, timeout=2
    )
    assert bad.returncode == 64 and not bad.stdout, (
        ' another token-grant resource or operation must refuse'
    )
