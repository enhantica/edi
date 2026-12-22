"""The application projects the same recorded inputs used by the report gate."""

import pytest

from tests.fixtures.rank_deficiency.selected_points import fitted_point_project
from tests.system.app.test_release_application_behavior import run_release_case


@pytest.mark.parametrize('kind', ['fixed', 'two-banks'])
def test_app_reads_the_selected_report_point(tmp_path, kind):
    fitted_point_project(tmp_path / kind, kind)
    suffix = kind.replace('-', '_')
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_point_projection_{suffix}'
    )
