"""The real application spells out undetermined fitted uncertainties in its table."""

from tests.system.app.test_release_application_behavior import run_release_case


def test_parameter_table_names_undetermined_uncertainties(tmp_path):
    run_release_case(
        tmp_path,
        'rank_deficiency',
        'RankDeficiency',
        'test_parameter_table_names_undetermined_uncertainties',
    )
