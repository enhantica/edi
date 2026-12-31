# SPDX-License-Identifier: BSD-3-Clause
"""Each browser check runs in one part of the WebAssembly tests; the report names a lost one."""

import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import active

ROOT = Path(__file__).resolve().parents[3]
CI = ROOT / 'tools/ci'
sys.path.insert(0, str(CI))
import run_report  # noqa: E402

pytestmark = pytest.mark.skipif(sys.platform == 'win32', reason='the browser job runs on Linux')

# What a pull request's one part checks, and what a complete run checks besides (ADR-0147).
ALWAYS = {
    'Survey event windows in the browser': {'tests/system/py/test_survey_events.py::test'},
    'Check the first click after opening a project': {'browser::first-click'},
    'Check Save and Discard during browser recovery': {'browser::recovery-write'},
    "Check the browser's kept data cache": {'browser::data-cache'},
    # The report lists no test of these two; a part that fails or misses them is red itself.
    'Stage the web surface': set(),
    "Check the web surface's notices": set(),
}
NIGHTLY = {
    'Check the site in the browser': {
        'browser::site-multithread',
        'browser::site-shim',
        'tests/system/py/test_e04_t11_wasm_fit.py::test',
        'tests/system/py/test_e04_t11_wasm_delivery.py::test',
        'tests/system/py/test_web_multithread_loader.py::test',
    },
    'Check the parallel engine in the browser': {'browser::parallel-timing'},
    'Check the browser fit routes and science': {'browser::parallel-fits'},
    'Check the one-worker browser fits and science': {'browser::one-worker-fits'},
}
PLANNED = {'pr': ALWAYS, 'night': ALWAYS | NIGHTLY}
PARTS = {'pr': ['1/1'], 'night': ['1/3', '2/3', '3/3']}

# Stands for every program behind pixi: it lists or records the test files it is given, as the
# outcomes plugin would, and notes that it was called.
PIXI = """
import os, sys
sys.path.insert(0, 'tools/ci')
import outcomes
with open(os.environ['CALLS'], 'a') as calls:
    calls.write('called\\n')
files = [arg for arg in sys.argv if arg.startswith('tests/system/py/') and arg.endswith('.py')]
part = os.environ.get('EDI_OUTCOME_PART')
if '--collect-only' in sys.argv:
    outcomes.append_list(os.environ['EDI_TEST_LIST'], part, [(f'{f}::test', True) for f in files])
elif files and part:
    record = outcomes.writer(part)
    for file in files:
        record.start(f'{file}::test')
        record.end(f'{file}::test', 'passed', 1.0, '')
if 'wasm-check' in sys.argv and files and part:  # wasm-check.sh records each build
    for check in ('site-multithread', 'site-shim'):
        target, test = outcomes.browser_check(check)
        outcomes.finish_check(target, test, 0, 1.0)
"""


class Run:
    """The WebAssembly test job's own steps, run in a copy of tools/ci with pixi replaced."""

    def __init__(self, folder: Path, job: dict, cadence: str) -> None:
        self.folder, self.job, self.cadence = folder, job, cadence
        self.calls, self.outcomes = folder / 'calls', folder / 'outcomes'
        self.refused: dict[str, dict[str, str]] = {}  # step, part: what a step that failed said
        shutil.copytree(CI, folder / 'tools/ci', ignore=shutil.ignore_patterns('__pycache__'))
        (folder / 'tests').mkdir()
        shutil.copy2(ROOT / 'tests/test-groups.json', folder / 'tests/test-groups.json')
        # No check of this run is a known failure; reading the real list takes most of the time.
        (folder / 'tools/ci/known-reds.toml').write_text('')
        programs = folder / 'bin'
        programs.mkdir()
        (folder / 'pixi.py').write_text(PIXI)
        for name, script in (('python3', ''), ('pixi', f'"{folder / "pixi.py"}"')):
            program = programs / name
            program.write_text(f'#!/bin/sh\nexec "{sys.executable}" {script} "$@"\n')
            program.chmod(0o755)
        self.environment = {
            **{key: value for key, value in os.environ.items() if not key.startswith('EDI_')},
            'PATH': f'{programs}{os.pathsep}{os.environ["PATH"]}',
            'CALLS': str(self.calls),
            'RUNNER_TEMP': str(folder),
            'GITHUB_RUN_ATTEMPT': '1',
            'EDI_OUTCOME_PLATFORM': 'WebAssembly',
        }

    def bash(self, script: str, **environment: str) -> str:
        """Run a script that must succeed."""
        done = self.shell(script, **environment)
        assert done.returncode == 0, f'The step must run: {script}\n{done.stderr}'
        return done.stdout

    def shell(self, script: str, **environment: str) -> subprocess.CompletedProcess:
        """Run a script as the job's shell does."""
        return subprocess.run(
            ['bash', '-e', '-c', script],
            cwd=self.folder,
            env=self.environment | environment,
            capture_output=True,
            text=True,
            check=False,
            timeout=20,
        )

    def parts(self) -> list[str]:
        """The names the job's matrix takes from the plan."""
        return json.loads(
            self.bash(f'python3 tools/ci/ci_shard.py matrix WebAssembly {self.cadence}')
        )

    def part(self, name: str) -> set[str]:
        """Run one part; give the steps that did more than say another part has the check."""
        [chooser] = [step for step in self.job['steps'] if step.get('id') == 'shard']
        output = self.folder / f'output-{name.partition("/")[0]}'
        self.bash(chooser['run'], SHARD=name, CI_CADENCE=self.cadence, GITHUB_OUTPUT=str(output))
        chosen = dict(line.split('=', 1) for line in output.read_text().splitlines())
        ready = {(step, 'outcome'): 'success' for step in ('site', 'toolchain', 'stage-web')}
        ran = set()
        for step in self.job['steps']:
            text = step.get('run', '') + ''.join(step.get('env', {}))
            if not re.search(r'steps\.shard\.outputs|outcomes\.py run |EDI_OUTCOME_PART', text):
                continue
            bindings = {'needs.changes.outputs.test_cadence': self.cadence}
            if not active(step, 'workflow_dispatch', outputs=ready, bindings=bindings):
                continue
            script = re.sub(
                r'\$\{\{ steps\.shard\.outputs\.(\w+) \}\}',
                lambda m: chosen.get(m[1], ''),
                step['run'],
            )
            assert '${{' not in script, f'{step["name"]} takes an input this test does not give'
            self.calls.write_text('')
            folder = self.outcomes / f'outcomes-WebAssembly-test-{chosen["k"]}-1'
            done = self.shell(script, EDI_OUTCOMES=str(folder), **step.get('env', {}))
            if done.returncode:
                self.refused.setdefault(step['name'], {})[name] = done.stderr
            if self.calls.read_text():
                ran.add(step['name'])
        return ran

    def missing(self) -> str:
        """What the report says of the records kept so far, against the build job's list."""
        target = self.outcomes / 'tests-WebAssembly-1/WebAssembly.jsonl'
        if not target.exists():
            self.bash(
                f'bash tools/ci/list-tests.sh "{target}"',
                APP_PLATFORM='WebAssembly',
                MODE='full',
                CADENCE=self.cadence,
            )
        expected, parts = run_report.gather(self.outcomes)
        return '\n'.join(run_report.account(expected, parts)[0])


def browser_job() -> dict:
    return yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text())['jobs'][
        'test-webassembly'
    ]


@pytest.mark.parametrize('cadence', PLANNED)
def test_each_browser_check_runs_in_one_part_and_the_report_misses_a_lost_one(tmp_path, cadence):
    run = Run(tmp_path, browser_job(), cadence)
    planned = PLANNED[cadence]
    assert run.parts() == PARTS[cadence], 'A complete run has three parts, a pull request one'
    ran = {name: run.part(name) for name in run.parts()}
    assert not run.refused, 'A check ends green in its own part and in each other part'
    assert sorted(step for steps in ran.values() for step in steps) == sorted(planned), (
        f'Each check of this run belongs to exactly one part: {ran}'
    )
    assert not run.missing(), 'The report finds a result of every check when each part ran'
    for name, steps in ran.items():
        folder = run.outcomes / f'outcomes-WebAssembly-test-{name.partition("/")[0]}-1'
        shutil.move(folder, tmp_path / 'lost')
        found = run.missing()
        shutil.move(tmp_path / 'lost', folder)
        lost = {test for step in steps for test in planned[step]}
        kept = {test for step in planned.keys() - steps for test in planned[step]}
        assert lost and all(f'{test}: no outcome' in found for test in lost), (
            f'The report names each check of a part that did not run: {found}'
        )
        assert not any(f'{test}:' in found for test in kept), 'It names no check of another part'
    assert not run.missing(), 'The records are whole again'


@pytest.mark.parametrize(
    'step', PLANNED['night'], ids=lambda step: step.lower().replace("'", '').replace(' ', '-')
)
def test_a_browser_check_that_asks_for_an_unknown_name_is_red_in_every_part(tmp_path, step):
    job = browser_job()
    [check] = [item for item in job['steps'] if item.get('name') == step]
    named = re.compile(r'steps\.shard\.outputs\.browser_\w+')
    assert len(named.findall(check['run'])) == 1, 'The step asks once whether its part runs it'
    check['run'] = named.sub('steps.shard.outputs.browser_misspelt', check['run'])
    run = Run(tmp_path, job, 'night')
    ran = {name: run.part(name) for name in run.parts()}
    assert all(step not in steps for steps in ran.values()), 'No part runs the check'
    assert run.refused.keys() == {step} and run.refused[step].keys() == ran.keys(), (
        f'The check no part has is red in every part, and only it: {run.refused}'
    )
    found = run.missing()
    for name, tests in PLANNED['night'].items():
        for test in tests:
            assert (f'{test}: no outcome' in found) is (name == step), (
                f'The report names the check that no part ran, and only it: {found}'
            )


@pytest.mark.parametrize('change', ['renamed', 'missing'])
def test_a_browser_check_that_the_plan_does_not_have_is_red_in_every_part(tmp_path, change):
    run = Run(tmp_path, browser_job(), 'night')
    table = tmp_path / 'tools/ci/ci-shards.json'
    plan = json.loads(table.read_text(encoding='utf-8'))
    unit = plan['units'].pop('browser_fits')
    if change == 'renamed':
        plan['units']['browser_fits_again'] = unit
    table.write_text(json.dumps(plan))
    ran = {name: run.part(name) for name in run.parts()}
    step = 'Check the browser fit routes and science'
    assert run.refused == {step: dict.fromkeys(PARTS['night'], 'No part runs browser_fits.\n')}, (
        'The check is red in every part and says why; a check of another part ends green'
    )
    assert sorted(name for steps in ran.values() for name in steps) == sorted(
        PLANNED['night'].keys() - {step}
    ), 'Every other check still runs in one part'
