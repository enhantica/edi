# SPDX-License-Identifier: BSD-3-Clause
"""Verify the Motif check and sync entry points against a separate Git build."""

import hashlib
import json
import os
import shlex
import shutil
import subprocess
import sys
import tomllib
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import active, ci_route, expression_value, load_workflow

ROOT = Path(__file__).resolve().parents[3]
ORACLE = json.loads((ROOT / 'tests/fixtures/icon_set/reference.json').read_text(encoding='utf-8'))
FONTS = {
    f'dist/ed-{style}.{extension}': f'{folder}/ed-{style}.{extension}'
    for style in ('solid', 'light', 'tech')
    for extension, folder in (
        ('ttf', 'app/resources/fonts/Icons'),
        ('woff2', 'website/surfaces/docs/assets/gui-icons'),
    )
}
REPORT = 'data/report/report.js'
REPORT_BLOB = 'dist/report-icons.js'
COPIES = {
    **FONTS,
    'dist/IconGlyphs.js': 'app/qml/Base/Gui/Style/IconGlyphs.js',
    'dist/icons.json': 'website/icons.json',
    REPORT_BLOB: REPORT,
}
PIN = 'tools/motif/pin.json'
BEGIN = b'// BEGIN GENERATED REPORT ICONS\n'
END = b'// END GENERATED REPORT ICONS\n'


def digest(data):
    return hashlib.sha256(data).hexdigest()


def git(repo, *args):
    return subprocess.check_output(['git', '-C', str(repo), *args], stderr=subprocess.PIPE)


def commit_build(repo):
    git(repo, 'add', '--', 'dist')
    git(
        repo,
        '-c',
        'user.name=Test',
        '-c',
        'user.email=test@example.test',
        'commit',
        '-qm',
        'Build icons',
    )
    return git(repo, 'rev-parse', 'HEAD').decode().strip()


@pytest.fixture
def icon_trees(tmp_path):
    product = tmp_path / 'edi'
    motif = tmp_path / 'motif'
    (motif / 'dist').mkdir(parents=True)
    git(motif, 'init', '-q')

    shutil.copytree(
        ROOT / 'tools/motif', product / 'tools/motif', ignore=shutil.ignore_patterns('__pycache__')
    )
    lint = product / 'tools/ci/lint.sh'
    lint.parent.mkdir(parents=True)
    shutil.copyfile(ROOT / 'tools/ci/lint.sh', lint)
    (product / '.github').mkdir()
    # The persistent lock belongs to the build directory, outside the synced outputs.
    (product / 'build').mkdir()
    (product / 'build/motif-sync.lock').write_bytes(b'\0')
    for source, relative in COPIES.items():
        data = (ROOT / relative).read_bytes()
        destination = product / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        destination.write_bytes(data)
        if relative == REPORT:
            data = BEGIN + data.split(BEGIN, 1)[1].split(END, 1)[0] + END
        assert digest(data) == ORACLE['sha256'][Path(source).name], (
            'The independent Motif build digest must authenticate each input to the test'
        )
        (motif / source).write_bytes(data)

    original = commit_build(motif)
    pin = {
        'commit': original,
        'files': {s: ORACLE['sha256'][Path(s).name] for s in COPIES},
    }
    (product / PIN).write_text(json.dumps(pin), encoding='utf-8')
    env = os.environ | {
        'MOTIF_REPO': str(motif),
        'XDG_CACHE_HOME': str(tmp_path / 'cache'),
        'GIT_TERMINAL_PROMPT': '0',
        'GIT_ALLOW_PROTOCOL': 'file',
        # Pixi can leave a relative cache prefix on Windows. Keep interpreter
        # writes outside every checkout whose whole tree the test snapshots.
        'PYTHONPYCACHEPREFIX': str(tmp_path.parent / 'pycache'),
    }
    env.pop('MOTIF_TOKEN', None)
    env.pop('MOTIF_OFFLINE', None)
    return product, motif, env


def pixi_task(task):
    config = tomllib.loads((ROOT / 'pixi.toml').read_text(encoding='utf-8'))
    assert task in config['tasks'], 'The documented Motif Pixi tasks must remain available'
    command = config['tasks'][task]
    command = command['cmd'] if isinstance(command, dict) else command
    command = shlex.split(command) if isinstance(command, str) else command
    return [sys.executable if command[0] == 'python' else command[0], *command[1:]]


def run(root, env, command):
    return subprocess.run(command, cwd=root, env=env, capture_output=True, text=True, check=False)


def lint_policy(root, env):
    bash = 'bash'
    if os.name == 'nt':
        # The Windows system Bash is a WSL launcher. The runner's Git supplies
        # the same shell GitHub Actions uses for steps declared with shell: bash.
        git_root = Path(git(root, '--exec-path').decode().strip()).parents[2]
        bash = str(git_root / 'bin/bash.exe')
        assert Path(bash).is_file(), 'Motif policy must run with Git for Windows Bash'
    return run(
        root,
        env,
        [
            bash,
            '-c',
            """
            motif_command=("$@")
            python3() { return 0; }
            pixi() {
                if [[ "$1 $2" == 'run motif-check' ]]; then
                    shift 2
                    echo 'motif policy invoked'
                    "${motif_command[@]}" "$@"
                fi
            }
            source tools/ci/lint.sh policy
            """,
            'motif-lint',
            *pixi_task('motif-check'),
        ],
    )


def motif_env(workflow, job, step, event, context, outputs=None):
    env = workflow.get('env', {}) | job.get('env', {}) | step.get('env', {})
    return {
        key: str(expression_value(env.get(key, "''"), event, outputs=outputs, **context))
        for key in ('MOTIF_TOKEN', 'MOTIF_OFFLINE')
    }


def workflow_routes(event, repository, fork, *, full=True):
    workflow = load_workflow(ROOT / '.github/workflows/ci.yml')
    lint = workflow['jobs']['lint']
    online = workflow['jobs']['motif-check']
    context = ci_route(
        workflow['jobs'],
        event,
        ('main' if full else 'dev') if event == 'pull_request' else '',
        ref=('refs/heads/main' if full else 'refs/heads/dev') if event == 'push' else None,
    ) | {'repository': repository, 'fork': fork}
    mint_action = 'actions/create-github-app-token@'
    tokens = [
        step
        for step in online['steps']
        if step.get('with', {}).get('repositories') == 'motif'
        and step.get('uses', '').startswith(mint_action)
    ]
    assert len(tokens) == 1, 'The protected Motif job must mint one repository-scoped token'
    (token,) = tokens
    assert token['with'].get('private-key') == '${{ secrets.CRYSTA_READ_KEY }}', (
        'Motif reads use the existing CRYSTA_READ_KEY secret'
    )
    (compare,) = [
        step for step in online['steps'] if step.get('run') == 'pixi run --skip-deps motif-check'
    ]
    (policy,) = [
        step for step in lint['steps'] if step.get('run') == 'bash tools/ci/lint.sh policy'
    ]
    assert online.get('environment') == 'crysta-source' and 'environment' not in lint, (
        'Motif credentials must stay in the reviewed environment while lint stays public'
    )
    assert all(not step.get('uses', '').startswith(mint_action) for step in lint['steps']), (
        'Offline lint must never mint an app token'
    )
    assert active(lint, event, **context) is (
        context['bindings']['needs.changes.outputs.mode'] in {'full', 'fast'}
    ), 'The offline Motif policy runs on full and fast test routes'
    assert active(policy, event, **context), 'The policy step is required when lint runs'
    assert online['steps'].index(token) < online['steps'].index(compare), (
        'The protected job must mint the token before comparing the pinned build'
    )
    assert all(not node.get('continue-on-error') for node in (online, token, compare)), (
        'A failed token mint or pinned-build comparison must fail the protected job'
    )
    enabled = active(online, event, **context)
    mints_token = enabled and active(token, event, **context)
    outputs = {(token['id'], 'token'): 'available-token' if mints_token else ''}
    compares = enabled and active(compare, event, outputs=outputs, **context)
    assert enabled == mints_token == compares, (
        'The protected job, token mint and comparison must select the same trusted route'
    )
    offline_env = motif_env(workflow, lint, policy, event, context, outputs)
    online_env = motif_env(workflow, online, compare, event, context, outputs)
    return mints_token, offline_env, online_env


@pytest.mark.parametrize(
    ('event', 'repository', 'fork', 'has_token', 'full'),
    [
        ('pull_request', 'enhantica/edi', False, False, True),
        ('push', 'enhantica/edi', False, False, True),
        ('workflow_dispatch', 'enhantica/edi', False, True, True),
        ('pull_request', 'enhantica/edi', True, False, True),
        ('push', 'contributor/edi', False, False, True),
        ('workflow_dispatch', 'contributor/edi', False, False, True),
        ('pull_request', 'enhantica/edi', False, False, False),
        ('push', 'enhantica/edi', False, False, False),
    ],
)
def test_motif_lint_workflow_respects_token_boundary(event, repository, fork, has_token, full):
    mints_token, offline_env, online_env = workflow_routes(event, repository, fork, full=full)
    assert mints_token == has_token, 'Only trusted upstream events may mint a Motif token'
    assert not offline_env['MOTIF_TOKEN'] and offline_env['MOTIF_OFFLINE'], (
        'Lint must remain tokenless and offline for every route'
    )
    assert online_env['MOTIF_TOKEN'] == ('available-token' if has_token else ''), (
        'The protected check must receive the minted token only on the trusted route'
    )
    assert not online_env['MOTIF_OFFLINE'], (
        'The protected check must compare the pinned build without an offline fallback'
    )


def test_fork_lint_checks_local_hashes_without_motif_access(icon_trees):
    product, motif, env = icon_trees
    _, workflow_env, _ = workflow_routes('push', 'contributor/edi', False)
    env.update(workflow_env, MOTIF_REPO=str(motif.with_name('unreachable-motif')))
    control = lint_policy(product, env)
    print(control.stdout + control.stderr)
    assert 'motif policy invoked' in control.stdout and control.returncode == 0, (
        'Tokenless fork lint must verify matching local hashes without fetching Motif'
    )

    _, _, online_env = workflow_routes('push', 'enhantica/edi', False)
    failed = run(product, env | online_env, pixi_task('motif-check'))
    assert failed.returncode != 0 and 'cannot fetch motif' in failed.stderr, (
        'The protected route must refuse an unavailable pinned build even when local hashes match'
    )

    table = product / COPIES['dist/icons.json']
    table.write_bytes(table.read_bytes() + b'\n')
    result = lint_policy(product, env)
    assert result.returncode != 0, 'Offline lint must still reject a changed local copy'


@pytest.mark.parametrize('source', COPIES)
def test_motif_lint_rejects_modified_copy_with_refreshed_pin_hash(icon_trees, source):
    product, motif, env = icon_trees
    _, _, online_env = workflow_routes('push', 'enhantica/edi', False)
    command = pixi_task('motif-check')
    control = run(product, env | online_env, command)
    assert control.returncode == 0 and 'icons equal motif' in control.stdout, (
        'The protected job must accept the identical pinned Motif build'
    )

    path = product / COPIES[source]
    build = (motif / source).read_bytes()
    if source == REPORT_BLOB:
        changed = build.replace(BEGIN, BEGIN + b'\n', 1)
        path.write_bytes(path.read_bytes().replace(build, changed, 1))
    else:
        changed = build + b'\n'
        path.write_bytes(changed)
    pin_path = product / PIN
    pin = json.loads(pin_path.read_text(encoding='utf-8'))
    pin['files'][source] = digest(changed)
    pin_path.write_text(json.dumps(pin), encoding='utf-8')

    result = run(product, env | online_env, command)
    assert result.returncode != 0 and 'differs from motif' in result.stderr, (
        'The protected job must refuse a changed copy with an updated local hash'
    )


def snapshot(product):
    return {
        path.relative_to(product): digest(path.read_bytes()) if path.is_file() else None
        for path in product.rglob('*')
    }


def changed_paths(before, after):
    return sorted(
        path
        for path in before.keys() | after.keys()
        if before.get(path, False) != after.get(path, False)
    )


def sync_command(commit, *, fail_replace=False):
    if not fail_replace:
        return [sys.executable, 'tools/motif/sync.py', commit]
    return [
        sys.executable,
        '-c',
        """
import os
import runpy
import sys
from pathlib import Path
replace = os.replace
target = Path('website/icons.json').resolve()

def fail_once(source, destination, *args, **kwargs):
    if Path(destination).resolve() == target:
        os.replace = replace
        print('injected publish refusal', flush=True)
        raise OSError('injected publish refusal')
    return replace(source, destination, *args, **kwargs)

os.replace = fail_once
sys.argv = ['tools/motif/sync.py', sys.argv[1]]
runpy.run_path(sys.argv[0], run_name='__main__')
        """,
        commit,
    ]


def test_motif_sync_updates_copies_and_pin_together(icon_trees):
    product, motif, env = icon_trees
    source = 'dist/IconGlyphs.js'
    changed = (motif / source).read_bytes() + b'\n'
    (motif / source).write_bytes(changed)
    target = commit_build(motif)

    command = pixi_task('motif-sync')
    result = run(product, env, [*command, target])
    print(result.stdout + result.stderr)
    assert result.returncode == 0, 'An available, valid build must sync successfully'
    assert (product / COPIES[source]).read_bytes() == changed, (
        'Sync must publish the changed resolver bytes'
    )
    pin = json.loads((product / PIN).read_text(encoding='utf-8'))
    assert pin['commit'] == target and pin['files'][source] == digest(changed), (
        'Sync must publish the commit and digest of the updated resolver'
    )


@pytest.mark.parametrize(
    'failure',
    ['report-destination', 'report-source', 'copy-destination', 'pin', 'publish-replace'],
)
def test_failed_motif_sync_preserves_every_copy_and_the_pin(icon_trees, failure):
    product, motif, env = icon_trees
    font = motif / 'dist/ed-solid.ttf'
    font.write_bytes(font.read_bytes() + b'\n')
    if failure == 'report-source':
        (motif / REPORT_BLOB).write_bytes(b'const ICONS = {};\n')
    elif failure == 'report-destination':
        report = product / REPORT
        report.write_bytes(report.read_bytes().replace(END, b'', 1))
    elif failure in {'pin', 'copy-destination'}:
        destination = product / (PIN if failure == 'pin' else 'website/icons.json')
        destination.unlink()
        destination.mkdir()
    target = commit_build(motif)
    before = snapshot(product)

    result = run(product, env, sync_command(target, fail_replace=failure == 'publish-replace'))
    if failure == 'publish-replace':
        assert 'injected publish refusal' in result.stdout, (
            'The injected I/O failure must reach the publish step'
        )
    print(result.stdout + result.stderr)
    assert result.returncode != 0, 'Sync must refuse the invalid source or destination'
    changed = changed_paths(before, snapshot(product))
    assert not changed, 'A refused Motif sync must preserve all outputs and the pin'


def changed_build(motif):
    files = {}
    for source in COPIES:
        path = motif / source
        data = path.read_bytes()
        data = data.replace(BEGIN, BEGIN + b'\n', 1) if source == REPORT_BLOB else data + b'\n'
        path.write_bytes(data)
        files[source] = digest(data)
    return {'commit': commit_build(motif), 'files': files}


def probe_command(probe, revision):
    driver = ROOT / 'tests/fixtures/icon_set/sync_probe.py'
    return [sys.executable, str(driver), probe, revision]


def test_failed_backup_read_leaves_no_staging_or_changes(icon_trees):
    product, motif, env = icon_trees
    build = changed_build(motif)
    before = snapshot(product)
    result = run(product, env, probe_command('backup-read', build['commit']))

    assert 'injected backup read refusal' in result.stdout, (
        'The injected read fault must reach the previous bytes of a real output'
    )
    assert result.returncode != 0, 'Sync must refuse when a rollback input cannot be read'
    changed = changed_paths(before, snapshot(product))
    assert not changed, (
        'An unreadable rollback input must leave every file and staging path unchanged'
    )


def test_failed_restore_still_restores_other_outputs_and_cleans_staging(icon_trees):
    product, motif, env = icon_trees
    build = changed_build(motif)
    failed = Path(COPIES['dist/ed-solid.ttf'])
    before = snapshot(product)
    result = run(product, env, probe_command('restore', build['commit']))

    assert 'injected late publish refusal' in result.stdout, (
        'The injected publish fault must reach a stage after multiple replacements'
    )
    assert 'injected restore refusal' in result.stdout, (
        'The injected restore fault must reach restoration of the first replaced file'
    )
    assert result.returncode != 0, 'An incomplete rollback must fail the sync'
    remaining = changed_paths(before, snapshot(product))
    assert remaining == [failed], (
        'Rollback must restore all other outputs and the pin and remove every staging file'
    )
    assert failed.as_posix() in result.stdout + result.stderr, (
        'A partial rollback must report the relative path that could not be restored'
    )
