"""Public checks for the Crysta Linux Python preparation handoff."""

import copy
import importlib.util
import json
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
