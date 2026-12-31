"""Every retained example must open through the production Qt pages."""

from __future__ import annotations

import os
from pathlib import Path

import pytest

from tests.fixtures.e04_t1.project_actor import (
    APP_IDS,
    COMMON_CASES,
    PROJECTS,
    assert_case_passed,
    is_verification,
    project_actor_case,
    run_projects,
)

ROOT = Path(__file__).resolve().parents[3]
APP_TESTS = ROOT / 'tests/unit/app'
FIXTURE_PROJECTS = [p for p in PROJECTS if p['id'] not in APP_IDS and not is_verification(p)]
VERIFICATION_PROJECTS = [p for p in PROJECTS if is_verification(p)]


@pytest.fixture(scope='module')
def acceptance_reference():
    # Frozen separate-surface wiring regression pins; never generated at GUI runtime.
    return str(ROOT / 'tests/fixtures/e04_t1/reference')


def runner():
    override = os.environ.get('EDI_APP_TEST_RUNNER')
    candidates = (
        [Path(override)]
        if override
        else [
            ROOT / 'build/app/app/edi_app_tests',
            ROOT / 'build/app/edi_app_tests',
        ]
    )
    binary = next((path for path in candidates if path.is_file()), None)
    assert binary is not None, 'I3/I10: app-build must produce the Qt Quick Test runner'
    return binary


@pytest.fixture(scope='module')
def existing_projects_run(acceptance_reference, request):
    return run_projects(request.session, str(runner()), acceptance_reference)


@pytest.mark.live_examples(
    'The app opening gate opens the entries from the actual published collection.'
)
def test_existing_projects_open_and_populate_pages(existing_projects_run):
    for case in COMMON_CASES:
        assert_case_passed(existing_projects_run, case)


@pytest.mark.live_examples(
    'The app opening gate opens the entries from the actual published collection.'
)
@pytest.mark.parametrize('example_id', APP_IDS)
def test_each_registered_example_executes_in_the_production_host(
    existing_projects_run, example_id
):
    assert_case_passed(existing_projects_run, project_actor_case(example_id))


@pytest.mark.parametrize('example_id', [project['id'] for project in VERIFICATION_PROJECTS])
def test_verification_directory_executes_in_the_production_host(existing_projects_run, example_id):
    assert_case_passed(existing_projects_run, project_actor_case(example_id))


@pytest.mark.parametrize('example_id', [project['id'] for project in FIXTURE_PROJECTS])
def test_retained_fixture_directory_executes_in_the_production_host(
    existing_projects_run, example_id
):
    assert_case_passed(existing_projects_run, project_actor_case(example_id))
