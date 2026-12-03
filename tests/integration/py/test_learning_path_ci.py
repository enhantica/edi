"""Check the sidebar declaration and the CI entry point for lesson notebooks."""

import re
import tomllib
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[3]


def test_sidebar_tab_order_in_the_workflow_page():
    qml = (ROOT / 'app/qml/Components/WorkflowPage.qml').read_text(encoding='utf-8')
    tabs = re.findall(r'objectName:\s*"sideBar\.tab\.(\w+)"', qml)
    assert tabs == ['basic', 'extras', 'info', 'text', 'tools', 'settings'], (
        'Sidebar controls must declare Main, Extra, Info, Text, Tools and Settings in order'
    )


def test_notebook_execution_is_a_required_step_of_notebook_ci():
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8'))
    job = workflow['jobs']['notebooks']
    tasks = tomllib.loads((ROOT / 'pixi.toml').read_text(encoding='utf-8'))['tasks']

    def runs_tutorials(name, seen):
        if name in seen:
            return False
        task = tasks.get(name, {})
        if isinstance(task, str):
            return 'website/run_notebooks.py' in task
        command = task.get('cmd', '')
        if 'website/run_notebooks.py' in command:
            return True
        return any(runs_tutorials(dep, {*seen, name}) for dep in task.get('depends-on', []))

    assert not job.get('continue-on-error', False), (
        'A lesson notebook failure must fail the notebooks CI job'
    )
    invocations = [
        (step, match[1])
        for step in job['steps']
        if (
            match := re.search(
                r'(?m)^\s*pixi run (?:--skip-deps )?([\w-]+)\s*$', step.get('run', '')
            )
        )
        and runs_tutorials(match[1], set())
    ]
    assert any(
        not step.get('continue-on-error', False)
        and (
            not step.get('if')
            or step['if'] == "${{ !cancelled() && steps.build.outcome == 'success' }}"
        )
        for step, _ in invocations
    ), 'Notebook CI must run all lesson notebooks after a successful build and propagate errors'
