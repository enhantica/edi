"""I6/F15: public job dependency observations and archive link destinations."""

from __future__ import annotations

import tomllib

import pytest

from tests.integration.py.test_e09_t75_native_workflow import TEST_JOBS, jobs
from tests.system.py.test_e09_t75_native_execution import (
    ROOT,
    assert_hosted_restore,
    hosted_restore,
    hosted_sample,
)


@pytest.mark.parametrize('platform', ['linux-64', 'osx-arm64'])
def test_job_dependency_rechecks_emit_exactly_one_sdk_line(platform, tmp_path):
    tasks = tomllib.loads((ROOT / 'pixi.toml').read_text())['tasks']
    assert any(
        step.get('run') == 'pixi run crysta-consumer'
        for step in jobs()[TEST_JOBS[platform]]['steps']
    ), 'I6 a later step of the job must run crysta-consumer with its dependencies'
    assert 'core-build' in tasks['crysta-consumer']['depends-on'], (
        'I6 that later step must repeat the native dependency'
    )
    context, steps = hosted_sample(tmp_path, 'core', platform)
    first = hosted_restore(context, steps)
    assert_hosted_restore(context, first)
    again = hosted_restore(context, [steps[0], ' '.join(tasks['core-build']['cmd'])])
    assert_hosted_restore(context, again)
    lines = [
        [line for line in run.stdout.splitlines() if line.startswith('crysta: using SDK ')]
        for run in (first, again)
    ]
    assert len(lines[0]) == 1, 'I6 the first core-build of a job must name its SDK once'
    assert not lines[1], 'I6 a repeated core-build in the same job must not name it again'


@pytest.mark.parametrize('kind', ['symlink-destination', 'hardlink-destination'])
def test_native_restore_refuses_links_escaping_the_native_tree(tmp_path, kind):
    control, steps = hosted_sample(tmp_path / 'matching', 'audit', 'linux-64')
    assert_hosted_restore(control, hosted_restore(control, steps))
    context, steps = hosted_sample(tmp_path / 'changed', 'audit', 'linux-64', kind)
    result = hosted_restore(context, steps)
    assert result.returncode != 0 and 'outside build/ci' in result.stderr, (
        'F15 a link out of build/ci must be refused by name: ' + result.stderr
    )
    link = context.root / 'build/ci/escape'
    assert not link.exists(), (
        'F15 a refused archive must not install a link to files outside build/ci'
    )
    assert not link.is_symlink(), 'F15 a refused archive must leave no dangling link'
