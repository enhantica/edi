"""The real application spells out undetermined fitted uncertainties in its table."""

import csv

import edi
import pytest

from tests.fixtures.rank_deficiency import fit_participation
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


@pytest.mark.parametrize('surface', ['summary', 'tooltip'])
def test_exact_fit_has_no_rank_advice(tmp_path, surface):
    materialize(tmp_path / 'display-project', 'perfect')
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_exact_fit_without_{surface}_advice'
    )


@pytest.mark.parametrize('mode', ['joint', 'pooled'])
def test_independent_groups_share_one_count_until_the_project_is_reopened(tmp_path, mode):
    materialize(tmp_path / mode, mode)
    run_release_case(
        tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_independent_groups_{mode}'
    )


@pytest.mark.parametrize(
    ('case', 'selector'),
    [
        ('near', 'test_two_terms_of_one_dataset_are_named_apart'),
        ('two-phases', 'test_scales_of_two_phases_are_named_apart'),
        ('moment', 'test_an_atoms_parameter_is_named_with_its_atom'),
    ],
    ids=['two-terms', 'two-phases', 'atom'],
)
def test_the_advice_names_each_parameter_apart(tmp_path, case, selector):
    materialize(tmp_path / case, case)
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', selector)


@pytest.mark.parametrize('state', ['live', 'reopened'])
def test_partially_determined_moment_keeps_independent_uncertainty(tmp_path, state):
    source = materialize(tmp_path / 'partial-moment', 'partial-moment')
    project = edi.Project.load(source)
    result = project.analysis.fit()
    assert 'structure.atom_site_moment[Co].crystalaxis_x' in result._undetermined_columns, (
        'The real fit supplies the unavailable x uncertainty and its fit start'
    )
    moment = project.structures['structure'].atom_site_moment['Co']
    moment.crystalaxis_x.value = 0.0
    # The independent coordinates carry the prescribed diagonal uncertainties.
    # This fixture tests propagation of a partial covariance, not its estimation.
    for axis, su in [(moment.crystalaxis_y, 0.2), (moment.crystalaxis_z, 0.3)]:
        axis.free = True
        axis.uncertainty = su
    project.report.html = False
    saved = tmp_path / 'partial-fit'
    project.save_as(saved)
    analysis = saved / 'analysis/analysis.edi'
    # A held fit stores the correlation of each determined pair, even when it is zero.
    analysis.write_text(
        analysis.read_text() + '\nloop_\n'
        '_fit_parameter_correlation.id\n'
        '_fit_parameter_correlation.source_kind\n'
        '_fit_parameter_correlation.parameter_unique_name_i\n'
        '_fit_parameter_correlation.parameter_unique_name_j\n'
        '_fit_parameter_correlation.correlation\n'
        '1 deterministic structure.atom_site_moment.Co.crystalaxis_y '
        'structure.atom_site_moment.Co.crystalaxis_z 0\n'
    )
    if state == 'live':
        materialize(tmp_path / 'moment', 'moment')
    else:
        reopened = edi.Project.load(saved)
        moment = reopened.structures['structure'].atom_site_moment['Co']
        assert moment.crystalaxis_x.value == 0.0, (
            'Reload keeps the independent orthogonal geometry'
        )
        assert moment.crystalaxis_y.uncertainty == 0.2, 'Reload preserves the finite y input s.u.'
        assert moment.crystalaxis_z.uncertainty == 0.3, 'Reload preserves the finite z input s.u.'
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_partial_moment_{state}')


def test_fitted_zero_scan_moment_agrees_between_tooltip_and_analysis(tmp_path):
    root = materialize(tmp_path / 'scan-moment-zero', 'moment')
    scan = root / 'scan'
    scan.mkdir()
    raw = (root / 'experiments/experiment.edi').read_text()
    (scan / 'only.xy').write_text(raw.split('_data.intensity_meas_su\n', 1)[1])
    analysis = root / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text().replace('type single', 'type sequential')
        + '\n_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.xy\n'
    )
    column = 'structure.atom_site_moment.Co.crystalaxis_x'
    with (root / 'analysis/results.csv').open('w', newline='') as stream:
        csv.writer(stream).writerows([
            [
                'file_path',
                'fit_result.reduced_chi_square',
                'fit_result.success',
                'fit_result.iterations',
                column,
                column + '.uncertainty',
            ],
            ['scan/only.xy', 0, 'True', 1, 1, 0],
        ])
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', 'test_zero_scan_moment')


@pytest.mark.parametrize('state', ['live', 'reopened', 'scan'])
def test_analysis_marks_only_the_endpoint_that_was_fitted(tmp_path, state):
    case = 'scan-endpoint' if state == 'scan' else 'held-endpoint'
    root = fit_participation.materialize(tmp_path / case, case)
    if state != 'live':
        project = edi.Project.load(root)
        held = project.experiments['bank'].background[0].intensity
        held.free = False
        result = project.analysis.fit()
        if state == 'scan':
            project.analysis.fitting_mode = 'sequential'
            result = project.analysis.fit()
        assert set(result.uncertainty) == {'experiment.background[pB].intensity'}, (
            'Only the endpoint measured by the real fit has an uncertainty entry'
        )
        assert (held.start_value, held.start_uncertainty) == (7.0, 0.25), (
            'The fixed endpoint has a real Undo snapshot before it is released'
        )
        held.free = True
        project.report.html = False
        project.save_as(tmp_path / 'saved-endpoint')
    run_release_case(tmp_path, 'rank_deficiency', 'RankDeficiency', f'test_held_endpoint_{state}')
