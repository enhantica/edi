"""The app tests of a pull request name each red file, and a missing test program is red."""

import json
import os
import re
import shutil
import subprocess
from pathlib import Path

import pytest
import yaml

from tests.fixtures.native_process import environment_bash

ROOT = Path(__file__).resolve().parents[3]
STEP = 'tools/ci/app-pr-tests.sh'
RUNNER = 'build/app/app/edi_app_tests'
PROGRAMS = ('build/app/app/edi_time_left_tests', 'build/scan-line-updates/scan_line_updates')
FILES = ('tst_first.qml', 'tst_second.qml', 'tst_third.qml')
RED = 'tst_second.qml'
# Stands in for the app's test program: one test in each file, reported as Qt Test reports it.
STAND_IN = """#!/bin/sh
case "$*" in *-functions*) echo 'Case::test_value()'; exit 0 ;; esac
case "$2" in */"$RED_FILE") red=$RED_KIND ;; esac
if [ "$red" = crash ]; then exit 139; fi
if [ "$red" = fail ]; then line='FAIL!  : edi_app::Case::test_value() not equal'; else
line='PASS   : edi_app::Case::test_value()'; fi
printf '%s\\nTotals: 1\\n' "$line" > "${4%,txt}"
[ "$red" != fail ]
"""


def program(path, text='#!/bin/sh\nexit 0\n'):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding='utf-8')
    path.chmod(0o755)


@pytest.fixture
def tree(tmp_path):
    """The step's own scripts beside three small test files and a stand-in for each program."""
    tools = tmp_path / 'tools/ci'
    tools.mkdir(parents=True)
    for source in (ROOT / 'tools/ci').iterdir():
        if source.suffix in {'.py', '.sh', '.json'}:
            shutil.copy(source, tools / source.name)
    # No failure is known beforehand: each one counts.
    (tools / 'known-reds.toml').write_text('', encoding='utf-8')
    cases = [f'tests/fixtures/app_cases/{name}' for name in FILES]
    (tmp_path / 'tests/fixtures/app_cases').mkdir(parents=True)
    for case in cases:
        (tmp_path / case).touch()
    groups = {'groups': {'app-user-data': {'paths': cases}}}
    (tmp_path / 'tests/test-groups.json').write_text(json.dumps(groups), encoding='utf-8')
    program(tmp_path / RUNNER, STAND_IN)
    for name in PROGRAMS:
        program(tmp_path / name)
    program(tmp_path / 'bin/cmake')
    return tmp_path


def run_step(tree, **setting):
    environment = {
        'PATH': f'{tree / "bin"}{os.pathsep}{os.environ["PATH"]}',
        'HOME': str(tree),
        'TMPDIR': str(tree),
        **setting,
    }
    return subprocess.run(
        [environment_bash(), STEP],
        cwd=tree,
        env=environment,
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )


def ends(output):
    """How the step says each Qt Quick file ended."""
    return dict(
        reversed(line)
        for line in re.findall(r'^qt-tier: (passed|FAILED) (\S+),', output, re.MULTILINE)
    )


def test_every_file_of_a_green_step_has_its_own_line(tree):
    done = run_step(tree)
    assert done.returncode == 0, 'the step is green when every file and program passes'
    assert ends(done.stdout) == dict.fromkeys(FILES, 'passed'), 'each file has a line of its own'


@pytest.mark.parametrize('kind', ['fail', 'crash'])
def test_a_red_file_names_itself_and_the_others_still_run(tree, kind):
    done = run_step(tree, RED_FILE=RED, RED_KIND=kind)
    assert done.returncode != 0, 'one red file makes the step red'
    assert ends(done.stdout) == dict.fromkeys(FILES, 'passed') | {RED: 'FAILED'}, (
        'the red file is named and the files around it still have their result'
    )
    assert f'1 files not well: {RED}' in done.stdout, 'the closing line names the red file'
    assert 'app-pr-tests: failed: app-user-data' in done.stderr, 'the step names the red part'


@pytest.mark.parametrize('state', ['absent', 'not a program'])
def test_a_missing_test_program_is_red(tree, state):
    runner = tree / RUNNER
    if state == 'absent':
        runner.unlink()
    else:
        runner.chmod(0o644)
    done = run_step(tree)
    assert done.returncode != 0, 'without the app test program the step is red, never skipped'
    assert f'{RUNNER} is not built' in done.stderr, 'the step says which program is missing'


def test_the_workflow_lets_the_step_fail_the_job():
    text = (ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8')
    steps = [
        (job, step)
        for job in yaml.safe_load(text)['jobs'].values()
        for step in job.get('steps', ())
        if STEP in str(step.get('run', ''))
    ]
    assert steps, 'the workflow runs the app tests of a pull request'
    for job, step in steps:
        assert step['run'].strip() == f'pixi run -e app --skip-deps bash {STEP}', (
            'nothing after the command hides its result'
        )
        assert 'continue-on-error' not in step, 'a red step is not passed over'
        host = next(each for each in job['steps'] if each.get('id') == 'apphost')
        assert 'continue-on-error' not in host, 'a build without the program is red by itself'
