# SPDX-License-Identifier: BSD-3-Clause
"""Exercise the workflow checks used by the CI lint job."""

import json
import re
import shutil
import subprocess
from types import SimpleNamespace

import pytest
import yaml

from tools.ci import ci_shape

LINUX_SDK_ROWS = '[{"platform":"linux-64","runner":"ubuntu-24.04"}]'
FULL_SDK_ROWS = (
    '[{"platform":"linux-64","runner":"ubuntu-24.04"},'
    '{"platform":"osx-arm64","runner":"macos-15"}]'
)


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


def test_sdk_lint_refuses_a_runner_matrix_read_at_runtime(monkeypatch):
    script = (
        'rows=$(<"$RUNNER_TEMP/sdk-matrix.json")\n'
        'printf "build=%s\\n" "$rows" >> "$GITHUB_OUTPUT"\n'
    )
    workflow = {
        'jobs': {
            'resolve': {
                'outputs': {'build': '${{ steps.build.outputs.build }}'},
                'steps': [{'id': 'build', 'shell': 'bash', 'run': script}],
            },
            'build': {
                'needs': 'resolve',
                'strategy': {
                    'matrix': {'include': '${{ fromJSON(needs.resolve.outputs.build) }}'}
                },
                'runs-on': '${{ matrix.runner }}',
            },
        },
    }

    def reject_process(*_args, **_kwargs):
        pytest.fail('Runner lint must statically check the matrix without running its producer')

    monkeypatch.setattr(subprocess, 'Popen', reject_process)
    problems = ci_shape.runner_problems('crysta-sdk.yml', workflow)
    assert any('crysta-sdk.yml' in problem and 'build' in problem for problem in problems), (
        'Runner lint must refuse the SDK build when the producer reads unknown rows at runtime'
    )


def test_sdk_lint_refuses_a_repository_variable_selecting_hosted_rows():
    matrix = {
        'include': (
            f"${{{{ fromJSON(inputs.linux-only && '{LINUX_SDK_ROWS}' || '{FULL_SDK_ROWS}') }}}}"
        ),
    }
    workflow = {
        'on': {'workflow_call': {'inputs': {'linux-only': {'type': 'boolean'}}}},
        'jobs': {
            'build': {'strategy': {'matrix': matrix}, 'runs-on': '${{ matrix.runner }}'},
        },
    }
    assert not ci_shape.runner_problems('crysta-sdk.yml', workflow), (
        'The declared input may select between complete hosted SDK rows'
    )

    matrix['include'] = matrix['include'].replace('inputs.linux-only', 'vars.SDK_LINUX_ONLY')
    problems = ci_shape.runner_problems('crysta-sdk.yml', workflow)
    assert any('crysta-sdk.yml' in problem and 'build' in problem for problem in problems), (
        'The SDK build must refuse a repository variable that selects even exclusively hosted rows'
    )


def test_sdk_lint_requires_a_runner_on_a_newly_added_matrix_combination():
    new_combination = {'platform': 'osx-arm64', 'runner': 'macos-15'}
    matrix = {
        'platform': ['linux-64'],
        'runner': ['ubuntu-24.04'],
        'include': [{'platform': 'linux-64', 'sdk': 'linux'}, new_combination],
    }
    workflow = {
        'jobs': {
            'build': {'strategy': {'matrix': matrix}, 'runs-on': '${{ matrix.runner }}'},
        },
    }
    assert not ci_shape.runner_problems('crysta-sdk.yml', workflow), (
        'An existing combination can inherit its runner and a new combination can name its own'
    )

    del new_combination['runner']
    problems = ci_shape.runner_problems('crysta-sdk.yml', workflow)
    assert any('crysta-sdk.yml' in problem and 'build' in problem for problem in problems), (
        'A new macOS combination cannot inherit the Linux runner from the matrix axis'
    )


def test_sdk_lint_requires_build_rows_on_both_routes():
    first_arm = f"inputs.linux-only && '{LINUX_SDK_ROWS}'"
    outputs = {'build': f"${{{{ {first_arm} || '{FULL_SDK_ROWS}' }}}}"}
    workflow = {
        'on': {'workflow_call': {'inputs': {'linux-only': {'type': 'boolean'}}}},
        'jobs': {
            'resolve': {'outputs': outputs},
            'build': {
                'needs': 'resolve',
                'strategy': {
                    'matrix': {'include': '${{ fromJSON(needs.resolve.outputs.build) }}'}
                },
                'runs-on': '${{ matrix.runner }}',
            },
        },
    }
    assert not ci_shape.runner_problems('crysta-sdk.yml', workflow), (
        'The SDK build can use a complete hosted matrix on each route'
    )

    outputs['build'] = f'${{{{ {first_arm} }}}}'
    problems = ci_shape.runner_problems('crysta-sdk.yml', workflow)
    assert any('crysta-sdk.yml' in problem and 'build' in problem for problem in problems), (
        'The SDK build must be refused when the full route supplies no build matrix'
    )


@pytest.mark.parametrize('over_cap', [False, True], ids=['at-cap', 'above-cap'])
@pytest.mark.parametrize(
    ('filename', 'job', 'cap'),
    [
        # Successful Actions jobs. Their 1.5x caps are 54.45, 113.88 and 154.95
        # minutes respectively, before rounding up.
        pytest.param('ci.yml', 'docs', 55, id='docs'),  # job 153066467617, 36.3 min
        pytest.param(
            'ci.yml', 'build-webassembly', 114, id='webassembly'
        ),  # job 154270594486, 75.92 min
        pytest.param(
            'crysta.yml', 'python-full-cache', 155, id='python-cache'
        ),  # job 152940167327, 103.3 min
        pytest.param('ci.yml', 'cli-native', 5, id='floor'),  # job 155847065637, 0.08 min
        # The wait step allows 21 minutes inside a 23-minute job.
        pytest.param('installers.yml', 'wait-for-test-feed', 23, id='waiting'),
        # The current release-candidate limit is provisional until the first success.
        pytest.param('ci.yml', 'cif', 90, id='unmeasured'),
    ],
)
def test_job_timeout_accepts_the_cap_and_refuses_the_next_minute(filename, job, cap, over_cap):
    limit = cap + int(over_cap)
    spec = {'runs-on': 'ubuntu-24.04', 'timeout-minutes': limit}
    fixture = {'jobs': {job: spec}}
    problems = ci_shape.runner_timeouts(filename, fixture)
    if over_cap:
        assert any(f'{filename}/{job}' in problem for problem in problems), (
            f'The workflow lint must name {filename}:{job} at the first whole minute over its cap'
        )
    else:
        assert not problems, (
            f'The workflow lint must accept {filename}:{job} at its policy limit of {cap} minutes'
        )


def test_first_success_replaces_the_provisional_timeout(tmp_path, monkeypatch):
    path = tmp_path / 'job-durations.json'
    monkeypatch.setattr(ci_shape, 'DURATIONS', path)
    name = 'ci.yml/cif'
    spec = {'runs-on': 'ubuntu-24.04', 'timeout-minutes': 90}
    workflow = {'jobs': {'cif': spec}}
    provisional = {'limit': 90, 'why': 'No successful release-candidate run yet'}
    table = {'measured': {}, 'waits': {}, 'unmeasured': {name: provisional}}
    path.write_text(json.dumps(table), encoding='utf-8')
    assert ci_shape.runner_timeouts('ci.yml', workflow) == [], (
        'The current limit must be allowed while there is no successful run'
    )

    table['measured'][name] = {'minutes': 12, 'run': 1, 'job': 2}
    path.write_text(json.dumps(table), encoding='utf-8')
    for limit in (90, 19):
        spec['timeout-minutes'] = limit
        assert any(name in problem for problem in ci_shape.runner_timeouts('ci.yml', workflow)), (
            f'The first success must forbid {limit} minutes even while the provisional row exists'
        )

    del table['unmeasured'][name]
    path.write_text(json.dumps(table), encoding='utf-8')
    spec['timeout-minutes'] = 18
    assert ci_shape.runner_timeouts('ci.yml', workflow) == [], (
        'The first successful 12-minute run must permit an 18-minute limit'
    )
    spec['timeout-minutes'] = 19
    assert any(name in problem for problem in ci_shape.runner_timeouts('ci.yml', workflow)), (
        'The first successful run must replace the provisional 90-minute allowance'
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
