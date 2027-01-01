"""The base branch's list of required jobs and steps holds on every route (ADR-0145)."""

import copy
import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.ci.check_cadence import planned, reach
from tests.fixtures.e09_t75_workflow import ci_route
from tools.ci import ci_shape

ROOT = Path(__file__).resolve().parents[3]
BASE = json.loads((ROOT / 'tools/ci/required-steps.json').read_text(encoding='utf-8'))
WORKFLOWS = ci_shape.read_workflows(ROOT / '.github/workflows')
MSVC = 'Build the app with MSVC, warnings as errors'


def step(workflows, job, name, filename='ci.yml'):
    return next(s for s in workflows[filename]['jobs'][job]['steps'] if s.get('name') == name)


def rename_job(w, _own):
    w['ci.yml']['jobs']['build-windows']['name'] = 'compile · Windows'


def rename_called_job(w, _own):
    w['crysta-archives.yml']['jobs']['resolve']['name'] = 'lookup'


def remove_job(w, _own):
    del w['ci.yml']['jobs']['audit']


def rename_step(w, _own):
    step(w, 'build-windows', MSVC)['name'] = 'Build the app'


def remove_step_and_entry(w, own):
    steps = w['ci.yml']['jobs']['build-windows']['steps']
    steps.remove(step(w, 'build-windows', MSVC))
    del own['workflows']['ci.yml']['build · Windows']['steps'][MSVC]


def remove_job_and_entry(w, own):
    del w['ci.yml']['jobs']['audit']
    del own['workflows']['ci.yml']['audit']
    for route in own['routes'].values():
        route['jobs'] = [name for name in route['jobs'] if name != 'audit']


def drop_the_entry_only(_w, own):
    del own['workflows']['ci.yml']['build · Windows']['steps'][MSVC]


def new_job_condition(w, _own):
    w['ci.yml']['jobs']['audit']['if'] = 'false'


def new_caller_condition(w, _own):
    w['ci.yml']['jobs']['crysta-sdk']['if'] = "github.event_name == 'push'"


def new_step_condition(w, _own):
    step(w, 'audit', 'Runtime-manifest equality audit')['if'] = "github.event_name == 'push'"


def step_failure_ignored(w, _own):
    step(w, 'audit', 'Runtime-manifest equality audit')['continue-on-error'] = True


def missing_part(w, _own):
    del w['ci.yml']['jobs']['system']['strategy']['matrix']['part'][1]


def missing_platform(w, _own):
    w['installers.yml']['jobs']['installers']['strategy']['matrix']['runner'].remove('macos-15')


def new_condition_accepted_by_its_own_list(w, own):
    new_step_condition(w, own)
    entry = own['workflows']['ci.yml']['audit']['steps']['Runtime-manifest equality audit']
    entry['if'] = ['', "github.event_name == 'push'"]


CHANGES = {
    change.__name__: change
    for change in (
        rename_job,
        rename_called_job,
        remove_job,
        rename_step,
        remove_step_and_entry,
        remove_job_and_entry,
        drop_the_entry_only,
        new_job_condition,
        new_caller_condition,
        new_step_condition,
        step_failure_ignored,
        missing_part,
        missing_platform,
        new_condition_accepted_by_its_own_list,
    )
}


def test_the_current_workflows_keep_the_list():
    assert ci_shape.contract_problems(BASE, BASE, WORKFLOWS) == []


def test_the_check_runs_from_its_two_files_alone(tmp_path):
    command = step(WORKFLOWS, 'lint', 'The required jobs and steps of every route')['run']
    files = ['tools/ci/ci_shape.py', 'tools/ci/required-steps.json']
    assert f'git archive "$base" {" ".join(files)} |' in command, (
        'The lint job takes the check and its list, and nothing else, from the base commit'
    )
    for name in files:
        (tmp_path / name).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(ROOT / name, tmp_path / name)
    done = subprocess.run(
        [sys.executable, tmp_path / files[0], '--required', tmp_path / files[1]],
        cwd=ROOT,
        env={key: value for key, value in os.environ.items() if key != 'PYTHONPATH'},
        check=False,
        capture_output=True,
        text=True,
    )
    assert done.returncode == 0, f'The check needs no file beside these two: {done.stderr}'
    assert 'is in place' in done.stdout, 'The check read the list and the workflows'


@pytest.mark.parametrize('name', CHANGES)
def test_a_lost_or_conditional_gate_is_refused(name):
    workflows, own = copy.deepcopy(WORKFLOWS), copy.deepcopy(BASE)
    CHANGES[name](workflows, own)
    assert ci_shape.contract_problems(BASE, own, workflows)


def test_a_declared_removal_takes_the_second_pull_request():
    row = {'workflow': 'ci.yml', 'job': 'build · Windows', 'step': MSVC}
    first = copy.deepcopy(BASE)
    first['retired'] = [{**row, 'date': '2026-12-17', 'reason': 'built elsewhere'}]
    assert ci_shape.contract_problems(BASE, first, WORKFLOWS) == []
    workflows, own = copy.deepcopy(WORKFLOWS), copy.deepcopy(BASE)
    remove_step_and_entry(workflows, own)
    assert ci_shape.contract_problems(first, own, workflows) == []
    own['retired'] = [row]
    assert ci_shape.contract_problems(first, own, workflows), 'A retired row says when and why'


def test_a_new_job_with_its_entry_needs_no_earlier_pull_request():
    workflows, own = copy.deepcopy(WORKFLOWS), copy.deepcopy(BASE)
    workflows['ci.yml']['jobs']['extra'] = {
        'name': 'extra',
        'steps': [{'name': 'Check', 'run': 'x'}],
    }
    own['workflows']['ci.yml']['extra'] = {'if': [[]], 'steps': {'Check': {}}}
    assert ci_shape.contract_problems(BASE, own, workflows) == []
    own['workflows']['ci.yml']['extra']['steps']['Other'] = {}
    assert ci_shape.contract_problems(BASE, own, workflows), 'A list must fit its own workflows'


def test_a_new_workflow_is_placed():
    workflows = {**WORKFLOWS, 'other.yml': {'jobs': {}}}
    assert ci_shape.contract_problems(BASE, BASE, workflows)


@pytest.mark.parametrize(
    ('route', 'event', 'base', 'ref', 'options'),
    [
        ('fast', 'pull_request', 'dev', None, planned()),
        ('fast', 'push', '', 'refs/heads/dev', planned()),
        (
            'candidate',
            'workflow_dispatch',
            '',
            'refs/heads/dev',
            planned(release=True, cif=True),
        ),
        ('nightly', 'workflow_dispatch', '', 'refs/heads/dev', planned(scheduled=True)),
        (
            'macOS full',
            'workflow_dispatch',
            '',
            'refs/heads/dev',
            planned(macos_full=True, macos_only=True),
        ),
    ],
)
def test_the_listed_jobs_run_on_their_route(route, event, base, ref, options):
    jobs = WORKFLOWS['ci.yml']['jobs']
    ran = reach(jobs, event, ci_route(jobs, event, base, ref=ref, bindings=options))
    for title in BASE['routes'][route]['jobs']:
        call = title.split(' / ')[0] if ' / ' in title else None
        keys = [call] if call else [k for k, job in jobs.items() if title in named(job, k)]
        assert keys and set(keys) <= ran, f'{title} does not run on the {route} route'


def named(job, key):
    return {ci_shape.PART.sub('', name) for name in ci_shape.job_names(job, key)}
