"""Share the catalogue transport and native project actors across their receipt tests."""

import pytest

from tests.fixtures.e04_t1.project_actor import (
    ROOT,
    project_cases_for_item,
    project_result,
    project_runner,
    run_projects,
)


@pytest.fixture(scope='session')
def project_actors(request):
    """Start the bounded actor pool without waiting for any individual project."""
    reference = str(ROOT / 'tests/fixtures/e04_t1/reference')
    with run_projects(request.session, str(project_runner()), reference) as actors:
        yield actors


@pytest.fixture
def existing_projects_run(request, project_actors):
    """Wait only for the native cases this test asserts."""
    return {case: project_result(project_actors[case])
            for case in project_cases_for_item(request.node)}
