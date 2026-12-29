"""Every retained example must open through the production Qt pages."""

from __future__ import annotations

import pytest

from tests.fixtures.e04_t1.project_actor import (
    APP_IDS,
    COMMON_CASES,
    PROJECTS,
    ROOT,
    assert_case_passed,
    is_verification,
    project_actor_case,
    project_runner,
)

APP_TESTS = ROOT / 'tests/unit/app'
runner = project_runner
FIXTURE_PROJECTS = [p for p in PROJECTS if p['id'] not in APP_IDS and not is_verification(p)]
VERIFICATION_PROJECTS = [p for p in PROJECTS if is_verification(p)]


def test_existing_projects_open_and_populate_pages(existing_projects_run):
    for case in COMMON_CASES:
        assert_case_passed(existing_projects_run, case)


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
