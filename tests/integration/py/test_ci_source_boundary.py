# SPDX-License-Identifier: BSD-3-Clause
"""Exercise the CI source boundary with GitHub workflow definitions and synthetic files."""

import os
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.native_process import fixture_shell

ROOT = Path(__file__).resolve().parents[3]


def workflow(relative):
    return yaml.safe_load((ROOT / '.github' / relative).read_text(encoding='utf-8'))


@pytest.mark.parametrize('name', ['crysta-archives', 'ci', 'pages', 'coverage', 'installers'])
def test_sdk_archive_handoff_carries_no_source_archive(name):
    jobs = workflow(f'workflows/{name}.yml')['jobs']
    references = []
    for job_id, job in jobs.items():
        for step in job.get('steps', []):
            command = step.get('run', '')
            if (
                '.tar' in command and 'crysta-src' in command
            ) or 'crysta_source_archive.py' in command:
                references.append(f'{job_id}/{step.get("name", step.get("id", "run"))}')
    assert not references, f'CI cannot create or request a crysta source archive: {references}'


def test_cold_and_warm_sdk_handoffs_never_implicitly_save_the_archive_directory():
    steps = workflow('workflows/crysta-archives.yml')['jobs']['resolve']['steps']
    assert not any('actions/cache' in step.get('uses', '') for step in steps), (
        'The workflow publishes verified files from the release rather than a compiler cache'
    )


@pytest.mark.parametrize(
    ('definition', 'old_key'),
    [
        ('workflows/crysta-archives.yml', 'crysta-objects-v1-'),
        ('workflows/ci.yml', 'ccache-core-'),
        ('workflows/ci.yml', 'ccache-app-'),
        ('workflows/ci.yml', 'ccache-app-windows-'),
        ('workflows/installers.yml', 'ccache-installer-'),
        ('actions/wasm-cache/action.yml', 'ccache-wasm-'),
    ],
)
def test_compiler_cache_can_never_restore_entries_from_before_output_checks(definition, old_key):
    data = workflow(definition)
    steps = data.get('runs', {}).get('steps', []) + [
        step for job in data.get('jobs', {}).values() for step in job.get('steps', [])
    ]
    for step in steps:
        if not step.get('uses', '').startswith('actions/cache'):
            continue
        inputs = step.get('with', {})
        keys = [str(inputs.get('key', '')), *str(inputs.get('restore-keys', '')).splitlines()]
        assert all(not key.strip().startswith(old_key) for key in keys), (
            f'{definition} must never restore a compiler cache from the prior {old_key} family'
        )


def test_unavailable_source_list_prevents_the_runner_shell_executing_a_step(tmp_path):
    step = tmp_path / 'step.sh'
    side_effect = tmp_path / 'step-ran'
    step.write_text('echo "raw step output"\ntouch "$SIDE_EFFECT"\n', encoding='utf-8')
    shell = ROOT / 'tools/ci/public_log.py'
    assert shell.is_file(), 'The runner must have its source-filtering shell'
    env = {key: value for key, value in os.environ.items() if not key.startswith('CRYSTA_')}
    env.update(
        GITHUB_ACTIONS='true',
        GITHUB_WORKSPACE=str(tmp_path),
        RUNNER_TEMP=str(tmp_path),
        SIDE_EFFECT=str(side_effect),
    )
    result = subprocess.run(
        [sys.executable, str(shell), str(step)],
        cwd=tmp_path,
        env=env,
        capture_output=True,
        text=True,
        timeout=10,
        check=False,
    )
    assert result.returncode != 0 and not side_effect.exists(), (
        'A runner missing its source line list must refuse before executing the step'
    )
    assert 'raw step output' not in result.stdout + result.stderr, (
        'A runner missing its source line list must not forward a child line'
    )


SDK_WORKFLOW = Path('.github/workflows/coverage.yml')


def run_source_policy(root):
    command = fixture_shell(root / 'bin', 'exec "$BASH" tools/ci/lint.sh policy')
    return subprocess.run(
        command, cwd=root, capture_output=True, text=True, timeout=10, check=False
    )


@pytest.fixture(scope='module')
def clean_source_policy(tmp_path_factory):
    tmp_path = tmp_path_factory.mktemp('source-policy')
    # Preserve the complete SDK workflow and its local action definitions in the fixture.
    workflow_path = tmp_path / SDK_WORKFLOW
    workflow_path.parent.mkdir(parents=True)
    shutil.copyfile(ROOT / SDK_WORKFLOW, workflow_path)
    shutil.copytree(ROOT / '.github/actions', tmp_path / '.github/actions')
    scripts = tmp_path / 'tools/ci'
    scripts.mkdir(parents=True)
    for name in ('lint.sh', 'portable_paths.py', 'source_publishers.py', 'web_size.py'):
        shutil.copyfile(ROOT / 'tools/ci' / name, scripts / name)
    rules = tmp_path / 'cmake/EdiGuiBase.cmake'
    rules.parent.mkdir()
    shutil.copyfile(ROOT / 'cmake/EdiGuiBase.cmake', rules)
    shutil.copytree(ROOT / 'app/resources/fonts', tmp_path / 'app/resources/fonts')
    for directory in ('tools/checks', 'tools/release'):
        shutil.copytree(
            ROOT / directory, tmp_path / directory, ignore=shutil.ignore_patterns('__pycache__')
        )
    for relative in ('data/release-interfaces.json', 'docs/release-notes/next.md'):
        destination = tmp_path / relative
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / relative, destination)
    core = tmp_path / 'core/src'
    core.mkdir(parents=True)
    for name in ('file_families.cpp', 'instrument_file.cpp'):
        shutil.copyfile(ROOT / 'core/src' / name, core / name)
    qml = tmp_path / 'app/qml'
    qml.mkdir(parents=True)
    (qml / 'FixtureTable.qml').write_text(
        'Item { TableRow { RowButtonCell {} } }\n', encoding='utf-8'
    )
    sandbox_bin = tmp_path / 'bin'
    sandbox_bin.mkdir()
    interpreter = shlex.quote(Path(sys.executable).as_posix())
    # Other lint gates have their own fixtures, including the C++ sources that portability, the
    # calls of the web app, the names of one system and the inventory of the fit record's readers
    # count.
    python = (
        'case "$1" in\n'
        '  tools/ci/ci_shape.py|tools/checks/cpp_portability.py'
        '|tools/checks/fit_readers.py'
        '|tools/checks/web_calls.py'
        '|tools/checks/one_platform.py'
        '|tools/checks/adrs.py'
        '|tests/fixtures/gui_contract_report/check_reducer.py'
        '|tools/docs/app_builtin_tutorials.py|tools/docs/lesson_estimates.py|tools/docs/card_targets.py)'
        ' exit 0 ;;\n'
        'esac\n'
        f'exec {interpreter} "$@"'
    )
    for name, program in {'pixi': 'exit 0', 'python3': python}.items():
        shim = sandbox_bin / name
        shim.write_text(f'#!/bin/sh\n{program}\n', encoding='utf-8', newline='\n')
        shim.chmod(0o755)
    clean = run_source_policy(tmp_path)
    assert clean.returncode == 0, (
        'The unmodified workflows pass the source-storage policy: ' + clean.stdout + clean.stderr
    )
    return tmp_path


@pytest.mark.parametrize(
    'mutation', ['publisher', 'combined-cache', 'implicit-pixi-cache', 'shell-override']
)
def test_policy_refuses_a_source_job_with_an_unchecked_output_path(
    tmp_path, mutation, clean_source_policy
):
    shutil.copytree(clean_source_policy, tmp_path, dirs_exist_ok=True)
    workflow_path = tmp_path / SDK_WORKFLOW
    content = yaml.safe_load(workflow_path.read_text(encoding='utf-8'))
    steps = content['jobs']['coverage']['steps']
    replacements = {
        'publisher': {
            'uses': 'actions/upload-artifact@ea165f8d65b6e75b540449e92b4886f43607fa02',
            'if': '${{ failure() }}',
            'with': {'name': 'unchecked', 'path': '${{ runner.temp }}/crysta/src'},
        },
        'combined-cache': {
            'uses': 'actions/cache@v4',
            'with': {'key': 'unchecked-objects', 'path': '${{ runner.temp }}/crysta/src'},
        },
        'implicit-pixi-cache': {
            'uses': 'prefix-dev/setup-pixi@5185adfbffb4bd703da3010310260805d89ebb11',
            'with': {'manifest-path': '${{ runner.temp }}/crysta/pixi.toml'},
        },
        'shell-override': {'run': 'cat "$CRYSTA_SRC/src/probe.cpp"', 'shell': 'bash'},
    }
    steps.append({'name': f'Planted {mutation}', **replacements[mutation]})
    workflow_path.write_text(yaml.safe_dump(content, sort_keys=False), encoding='utf-8')
    changed = run_source_policy(tmp_path)
    assert changed.returncode == 1 and (
        f"source-publishers: coverage.yml/coverage: 'Planted {mutation}'" in changed.stderr
    ), f'The source-storage policy must report the planted {mutation}: {changed.stderr}'
