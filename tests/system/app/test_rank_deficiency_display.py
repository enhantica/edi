"""The real application spells out undetermined fitted uncertainties in its table."""

import edi
import pytest

from tests.fixtures.rank_deficiency.lifecycles import materialize
from tests.system.app.test_release_application_behavior import run_release_case


def test_parameter_table_names_undetermined_uncertainties(tmp_path):
    run_release_case(
        tmp_path,
        'rank_deficiency',
        'RankDeficiency',
        'test_parameter_table_names_undetermined_uncertainties',
    )


@pytest.mark.parametrize('surface', ['summary', 'width', 'moment', 'reopened_moment'])
def test_fitted_uncertainty_at_the_app_boundary(tmp_path, surface):
    if surface.endswith('moment'):
        source = materialize(tmp_path / 'moment', 'moment')
        if surface == 'reopened_moment':
            project = edi.Project.load(source)
            result = project.analysis.fit()
            assert (
                'structure.atom_site_moment[Co].crystalaxis_x' in result._undetermined_columns
            ), 'The real magnetic fit leaves the authored oblique component undetermined'
            project.report.html = False
            project.save_as(tmp_path / 'saved')
    else:
        materialize(tmp_path / 'display-project', 'perfect')
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_fitted_uncertainty_{surface}'
    )
