"""Exercise the assistant's pull request route to the real WebAssembly build task."""

from pathlib import Path

import pytest

from tests.fixtures.e09_t75_workflow import active, ci_route, load_workflow
from tools.ci.fast_inputs import groups

ROOT = Path(__file__).resolve().parents[3]
JOBS = load_workflow(ROOT / '.github/workflows/ci.yml')['jobs']


@pytest.mark.parametrize(
    'path', ['app/src/assistant_view_model.cpp', 'app/src/assistant_work_report.hpp']
)
def test_assistant_pull_request_runs_wasm_compiler_task(path):
    event = 'pull_request'
    route = ci_route(JOBS, event, 'dev')
    assert groups([path]) == {'app'}, 'Assistant changes request the fast Linux application checks'
    step = next(s for s in JOBS['build-linux']['steps'] if s.get('id') == 'apphost')
    assert active(JOBS['build-linux'], event, **route), 'Fast PRs reach the Linux build'
    assert active(
        step,
        event,
        outputs={('inputs', 'run'): 'true', ('build', 'outcome'): 'success'},
        **route,
    ), 'Fast PRs reach the application build when its prep step selects the app'
    assert not active(JOBS['build-webassembly'], event, **route), (
        'Assistant PRs use the fast Linux route while the candidate qualifies WebAssembly'
    )


def test_assistant_pull_request_compiles_after_an_unrelated_app_failure():
    event = 'workflow_dispatch'
    route = ci_route(JOBS, event, bindings={'inputs.release': True})
    producer = JOBS['build-webassembly']
    assert {'build-linux', 'test-linux'}.isdisjoint(producer['needs']), (
        'The candidate browser build does not depend on the desktop build or tests'
    )
    assert active(producer, event, **route), 'The release candidate must build the browser app'
    step = next(s for s in producer['steps'] if s.get('id') == 'site')
    ready = {('toolchain', 'outcome'): 'success'}
    assert active(step, event, outputs=ready, **route) and not step.get('continue-on-error'), (
        'Installing the toolchain leads to a required WebAssembly build'
    )
    assert 'pixi run -e app --skip-deps wasm-build' in step['run'], (
        'The candidate executes the canonical WebAssembly compiler task'
    )
    checks = JOBS['test-webassembly']
    assert 'build-webassembly' in checks['needs'], (
        'Browser checks consume the compiled app from this run'
    )
    assert not active(checks, event, states={'build-webassembly': 'failure'}, **route), (
        'Browser checks cannot stand in for a failed compiler'
    )
