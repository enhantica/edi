# SPDX-License-Identifier: BSD-3-Clause
"""Exercise the workflow checks used by the CI lint job."""

import re
import shutil
from types import SimpleNamespace

import pytest
import yaml

from tools.ci import ci_shape


def load_yaml(text):
    if hasattr(yaml, 'CSafeLoader'):
        return yaml.load(text, Loader=yaml.CSafeLoader)
    return yaml.safe_load(text)


@pytest.mark.parametrize(
    'runner',
    [
        'self-hosted',
        ['self-hosted', 'macOS'],
        {'group': 'self-hosted', 'labels': 'macOS'},
        '${{ vars.MAC_RUNNER }}',
        "${{ fromJSON(vars['MAC_RUNNER']) }}",
        {'labels': '${{ vars.MAC_RUNNER }}'},
    ],
    ids=['label', 'list', 'group', 'variable', 'indexed-variable', 'variable-labels'],
)
def test_workflow_lint_refuses_untrusted_runner(tmp_path, monkeypatch, capsys, runner):
    workflow_dir = tmp_path / 'workflows'
    shutil.copytree(ci_shape.WORKFLOWS, workflow_dir)
    monkeypatch.syspath_prepend(str(ci_shape.ROOT / 'tools/ci'))
    monkeypatch.setattr(ci_shape, 'WORKFLOWS', workflow_dir)
    monkeypatch.setattr(ci_shape, 'yaml', SimpleNamespace(safe_load=load_yaml))
    baseline = ci_shape.main([])
    original = capsys.readouterr().err.splitlines()

    path = workflow_dir / 'labels.yml'
    workflow = yaml.safe_load(path.read_text(encoding='utf-8'))
    workflow['jobs']['labels']['runs-on'] = runner
    path.write_text(yaml.safe_dump(workflow), encoding='utf-8')

    status = ci_shape.main([])
    findings = set(capsys.readouterr().err.splitlines()) - set(original)
    job_diagnostic = any(
        'labels.yml' in line and ('runner' in line or 'runs-on' in line) for line in findings
    )
    assert status == 1 and job_diagnostic, (
        f'Workflow lint must name the fixture using a self-hosted or variable-selected runner. '
        f'Baseline status {baseline}, new diagnostics {sorted(findings)}'
    )


# Successful Actions job durations in minutes. The run IDs identify the maximum of the
# four sampled runs, excluding failures and time spent in the queue.
@pytest.mark.parametrize(
    ('filename', 'job', 'maximum'),
    [
        ('ci.yml', 'docs', 30),  # run 49655160939
        ('ci.yml', 'build-webassembly', 45),  # run 49655160939
        ('crysta.yml', 'python-full-cache', 103),  # run 49655160939
    ],
)
def test_measured_job_timeout_rejects_the_first_minute_over_the_cap(filename, job, maximum):
    workflow = yaml.safe_load((ci_shape.WORKFLOWS / filename).read_text(encoding='utf-8'))
    spec = workflow['jobs'][job]
    fixture = {'jobs': {job: spec}}
    cap = 3 * maximum // 2
    spec['timeout-minutes'] = cap
    assert ci_shape.runner_timeouts(filename, fixture) == [], (
        'The workflow lint must accept the largest whole minute within the measured cap'
    )
    spec['timeout-minutes'] = cap + 1
    problems = ci_shape.runner_timeouts(filename, fixture)
    assert any(job in problem for problem in problems), (
        f'The workflow lint must name {filename}:{job} at the first whole minute over its cap'
    )


def test_timeout_lint_requires_a_successful_measurement_for_a_new_job():
    job = 'unmeasured-fixture-job'
    workflow = {'jobs': {job: {'runs-on': 'ubuntu-24.04', 'timeout-minutes': 20}}}
    problems = ci_shape.runner_timeouts('ci.yml', workflow)
    assert any(job in problem for problem in problems), (
        'A valid GitHub timeout is insufficient when the runner job has no measured maximum'
    )


def test_python_cache_can_restore_objects_built_for_a_previous_pin():
    workflow = yaml.safe_load((ci_shape.WORKFLOWS / 'crysta.yml').read_text(encoding='utf-8'))
    restore = [
        step['with']
        for step in workflow['jobs']['python-full-cache']['steps']
        if step.get('uses', '').startswith('actions/cache/restore@')
        and step.get('with', {}).get('key', '').startswith('ccache2-crysta-python-full-')
    ]
    assert len(restore) == 1, 'The Python cache preparation job must restore its own cache family'
    inputs = restore[0]
    match = re.search(r'\$\{\{\s*inputs\.crysta-sha\s*}}', inputs['key'])
    assert match, 'The exact Python cache key must still identify the pinned commit'
    shared = inputs['key'][: match.start()]
    assert shared in inputs['restore-keys'].splitlines(), (
        'A fallback must keep the compiler and workflow key while allowing an earlier crysta pin'
    )
