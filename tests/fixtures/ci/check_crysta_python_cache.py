"""Public checks for the Crysta Linux Python preparation handoff."""

import copy
import importlib.util
import json
import subprocess
from pathlib import Path
from subprocess import CompletedProcess

import pytest

from tests.fixtures.e09_t75_workflow import active, load_workflow

ROOT = Path(__file__).resolve().parents[3]
CRYSTA = load_workflow(ROOT / '.github/workflows/crysta.yml')['jobs']
TABLE = json.loads((ROOT / 'tools/ci/ci-shards.json').read_text(encoding='utf-8'))


def module(name):
    spec = importlib.util.spec_from_file_location(name, ROOT / f'tools/ci/{name}.py')
    loaded = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(loaded)
    return loaded


def test_full_linux_plan_keeps_coverage_shards_behind_one_preparation_job():
    rows = module('ci_shard').crysta_matrix(TABLE, 'Linux', ['nightly', 'others'])
    counts = TABLE['crysta_python_full']['Linux']
    assert sum(counts.values()) == len(rows) == 8
    for group, count in counts.items():
        shards = [row['shard'] for row in rows if row['group'] == group]
        assert shards == [f'{n}/{count}' for n in range(1, count + 1)]
    linux = {'inputs.linux': True}
    assert active(CRYSTA['python-full-cache'], 'workflow_dispatch', bindings=linux)
    assert active(CRYSTA['python-full'], 'workflow_dispatch', bindings=linux)
    for state in ('failure', 'skipped'):
        assert not active(
            CRYSTA['python-full'],
            'workflow_dispatch',
            states={'python-full-cache': state},
            bindings=linux,
        )


def test_only_the_parts_that_read_the_observers_wait_for_them():
    shape = module('ci_shape')
    linux = {'inputs.linux': True}
    for state in ('failure', 'skipped'):
        states = {'python-observers-cache': state}
        ready = {
            key: active(CRYSTA[key], 'workflow_dispatch', states=states, bindings=linux)
            for key in ('python-full', 'python-full-nightly', 'avx512')
        }
        assert ready == {'python-full': True, 'python-full-nightly': False, 'avx512': False}
    waiting = 'Only the nightly Crysta Python parts must wait for the web observers'
    broken = copy.deepcopy(CRYSTA)
    broken['python-full']['needs'].append('python-observers-cache')
    assert shape.crysta_python_cache_shape(broken) == [waiting]
    broken = copy.deepcopy(CRYSTA)
    broken['python-full-nightly']['needs'].remove('python-observers-cache')
    assert shape.crysta_python_cache_shape(broken) == [waiting]
    broken = copy.deepcopy(CRYSTA)
    steps = broken['python-full-nightly']['steps']
    steps.remove(
        next(
            step
            for step in steps
            if step.get('name') == "Download this run's prepared SIMD observers"
        )
    )
    assert shape.crysta_python_cache_shape(broken) == [
        'The nightly Crysta Python parts must take the simd observers'
    ]


def test_the_two_observer_parts_build_each_of_crystas_observers_once(tmp_path):
    step = next(
        step
        for step in CRYSTA['python-observers-cache']['steps']
        if step.get('name') == 'Build the observers once'
    )
    log = tmp_path / 'built'
    fake = tmp_path / 'python3'
    fake.write_text(
        '#!/bin/sh\nwhile [ "$1" != python ]; do shift; done\nshift\necho "$*" >>"$LOG"\n'
    )
    fake.chmod(0o755)
    (tmp_path / 'crysta').mkdir()
    for row in CRYSTA['python-observers-cache']['strategy']['matrix']['include']:
        env = {
            'PATH': f'{tmp_path}:/usr/bin:/bin',
            'LOG': str(log),
            'PART': row['part'],
            'RUNNER_TEMP': str(tmp_path),
            'GITHUB_WORKSPACE': str(ROOT),
        }
        subprocess.run(['bash', '-eo', 'pipefail', '-c', step['run']], env=env, check=True)
    parallel = 'tests/fixtures/web_parallel/build.py'
    simd = '-m tests.fixtures.web_simd.build'
    assert log.read_text(encoding='utf-8').splitlines() == [
        *(f'{parallel} {m}' for m in ('serial', 'threaded', 'serial-dispatch', 'range-overrun')),
        f'{parallel} openmp',
        f'{simd} enabled --output build/web-simd/native',
        f'{simd} scalar --output build/web-simd/native-scalar',
        f'{simd} fallback --output build/web-simd/native-fallback',
    ]


def test_exact_cache_hit_only_prepares_the_cache_tooling():
    steps = CRYSTA['python-full-cache']['steps']
    prepare = next(
        step
        for step in steps
        if step.get('name') == 'Prepare the numerical suite dependencies once'
    )
    for hit in ('true', 'false'):
        assert active(
            prepare,
            'workflow_dispatch',
            outputs={('warm-cache', 'cache-hit'): hit},
        ) is (hit == 'false')


def test_shape_refuses_cache_download_after_the_editable_install():
    shape = module('ci_shape')
    assert shape.crysta_python_cache_shape(CRYSTA) == []
    broken = copy.deepcopy(CRYSTA)
    steps = broken['python-full']['steps']
    i = next(
        i for i, step in enumerate(steps) if step.get('uses') == 'actions/download-artifact@v4'
    )
    steps.append(steps.pop(i))
    assert shape.crysta_python_cache_shape(broken) == [
        'Crysta Linux Python shards must restore the exact cache before installation'
    ]


@pytest.mark.parametrize(
    ('group', 'expected'),
    [('nightly', ['cpp-build', 'web-parallel-observers']), ('!nightly', ['cpp-build'])],
)
def test_cache_preparation_runs_dependencies_without_pytest(
    tmp_path, monkeypatch, group, expected
):
    tools = module('crysta_tasks')
    deps = [{'task_name': name} for name in ['cpp-build', 'web-parallel-observers']]
    tasks = [
        {'name': 'cpp-build'},
        {'name': 'web-parallel-observers'},
        {'name': 'suite-coverage', 'depends_on': deps},
    ]
    executed = []

    def run(command, **_):
        if command[:3] == ['pixi', 'task', 'list']:
            return CompletedProcess(
                command, 0, json.dumps([{'environment': 'cpp-ci', 'tasks': tasks}])
            )
        executed.append((command[command.index('run') + 1], command[-1]))
        return CompletedProcess(command, 0)

    monkeypatch.setenv('CRYSTA_PYTEST_GROUP', group)
    monkeypatch.setattr(tools.subprocess, 'run', run)
    assert (
        tools.main([
            '--root',
            str(tmp_path),
            '--findings',
            str(tmp_path),
            '--dependencies-only',
            'cpp-ci',
            'suite-coverage',
        ])
        == 0
    )
    assert executed == [('check', name) for name in expected]
