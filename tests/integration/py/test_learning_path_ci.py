"""Check the sidebar declaration and the CI entry point for lesson notebooks."""

import re
import tomllib
from pathlib import Path

import yaml

from tests.fixtures.e09_t75_workflow import active

ROOT = Path(__file__).resolve().parents[3]


def test_sidebar_tab_order_in_the_workflow_page():
    qml = (ROOT / 'app/qml/Components/WorkflowPage.qml').read_text(encoding='utf-8')
    tabs = re.findall(r'objectName:\s*"sideBar\.tab\.(\w+)"', qml)
    assert tabs == ['basic', 'extras', 'info', 'text', 'tools', 'settings'], (
        'Sidebar controls must declare Main, Extra, Info, Text, Tools and Settings in order'
    )


def test_notebook_execution_is_a_required_step_of_notebook_ci():
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8'))
    job = workflow['jobs']['docs']
    tasks = tomllib.loads((ROOT / 'pixi.toml').read_text(encoding='utf-8'))['tasks']
    assert tasks['lessons-run']['cmd'] == ['python', 'website/run_notebooks.py', '--lessons'], (
        'The CI task runs the numbered lessons through the notebook execution entry point'
    )

    assert not job.get('continue-on-error', False), (
        'A lesson notebook failure must fail the notebooks CI job'
    )
    invocations = [step for step in job['steps'] if step.get('run') == 'pixi run lessons-run']
    assert len(invocations) == 1, 'Docs CI has exactly one numbered lesson notebook execution'
    [step] = invocations
    assert not step.get('continue-on-error'), 'A numbered lesson notebook failure must propagate'
    for event, nightly in [('schedule', True), ('workflow_dispatch', True), ('push', False)]:
        for outcome in ('success', 'failure', 'skipped'):
            assert active(
                step,
                event,
                outputs={('build', 'outcome'): outcome},
                bindings={'env.NIGHTLY': str(nightly).lower()},
            ) == (nightly and outcome == 'success'), (
                'The nightly and release docs routes run lesson notebooks only after a good build'
            )
