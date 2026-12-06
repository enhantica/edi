"""Check the sidebar declaration and the CI entry point for lesson notebooks."""

import re
import tomllib
from pathlib import Path

import yaml

from tests.fixtures.e09_t75_workflow import active, expression_value
from tests.integration.py.test_e04_t1_app_contract import CADENCE_ROUTES, cadence_route

ROOT = Path(__file__).resolve().parents[3]


def test_sidebar_tab_order_in_the_workflow_page():
    qml = (ROOT / 'app/qml/Components/WorkflowPage.qml').read_text(encoding='utf-8')
    tabs = re.findall(r'objectName:\s*"sideBar\.tab\.(\w+)"', qml)
    assert tabs == ['basic', 'extras', 'info', 'text', 'tools', 'settings'], (
        'Sidebar controls must declare Main, Extra, Info, Text, Tools and Settings in order'
    )


def test_notebook_execution_is_a_required_step_of_notebook_ci():
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8'))
    jobs = workflow['jobs']
    job = jobs['docs']
    tasks = tomllib.loads((ROOT / 'pixi.toml').read_text(encoding='utf-8'))['tasks']
    assert tasks['lessons-run']['cmd'] == ['python', 'website/run_notebooks.py', '--lessons'], (
        'The CI task runs the numbered lessons through the notebook execution entry point'
    )

    assert not job.get('continue-on-error', False), (
        'A lesson notebook failure must fail the notebooks CI job'
    )

    scenario = [cadence_route(jobs, name) for name in CADENCE_ROUTES]
    assert_source_notebook_routes(job, scenario)


def source_notebook_steps(job):
    steps = job['steps']
    matches = [
        [step for step in steps if step.get(field) == value]
        for field, value in (
            ('id', 'build'),
            ('id', 'notebook-collection'),
            ('run', 'pixi run notebooks-run'),
            ('run', 'pixi run lessons-run'),
        )
    ]
    assert all(len(group) == 1 for group in matches), (
        'Docs CI has one native build, collection preparation and execution of each source cohort'
    )
    build, collection, tutorials, lessons = (group[0] for group in matches)
    assert (
        steps.index(build)
        < steps.index(collection)
        < min(steps.index(tutorials), steps.index(lessons))
    ), 'The native build and candidate collection precede both source notebook steps'
    assert collection['run'].splitlines() == [
        'collection=$(mktemp -d "$RUNNER_TEMP/notebook-collection.XXXXXX")',
        'pixi run python tools/data/build_collection.py populate "$collection"',
        'pixi run python tools/data/build_collection.py index "$collection"',
        'pixi run python tools/data/build_collection.py check "$collection"',
        'printf \'path=%s\\n\' "$collection" >> "$GITHUB_OUTPUT"',
    ], 'Docs prepare, index and check the candidate collection before publishing its path'
    assert not collection.get('continue-on-error'), 'A failed collection must fail Docs CI'
    for step in (tutorials, lessons):
        assert not step.get('continue-on-error'), 'Both source notebook failures must propagate'
        assert step['env']['EDI_COLLECTION'] == '${{ steps.notebook-collection.outputs.path }}', (
            'Each source notebook reads the same verified candidate collection'
        )
    return collection, (tutorials, lessons)


def assert_source_notebook_routes(job, scenarios):
    collection, consumers = source_notebook_steps(job)
    for event, route, full in scenarios:
        enabled = expression_value(job['env']['NIGHTLY'], event, **route)
        assert enabled is full, 'Source notebooks retain the full Docs cadence'
        context = {**route, 'bindings': {**route['bindings'], 'env.NIGHTLY': str(enabled).lower()}}
        outcomes = ('success', 'failure', 'skipped', 'cancelled')
        for outcome in outcomes:
            assert active(
                collection, event, outputs={('build', 'outcome'): outcome}, **context
            ) is (full and outcome == 'success'), (
                'Collection preparation follows a successful native build on the full route'
            )
        assert not active(
            collection,
            event,
            outputs={('build', 'outcome'): 'success'},
            cancelled=True,
            **context,
        ), 'Workflow cancellation stops collection preparation'
        for step in consumers:
            for outcome in outcomes if full else ('skipped',):
                assert active(
                    step, event, outputs={('notebook-collection', 'outcome'): outcome}, **context
                ) is (outcome == 'success'), (
                    'The source notebook step requires a successful candidate collection'
                )
            assert not active(
                step,
                event,
                outputs={('notebook-collection', 'outcome'): 'success'},
                cancelled=True,
                **context,
            ), 'Workflow cancellation stops source notebook execution'
