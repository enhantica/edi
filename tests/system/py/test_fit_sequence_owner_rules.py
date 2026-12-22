"""Check sequence aperture and phase-scale policies with standalone crysta data."""

import edi
import pytest

from tests.fixtures.assistant_sequence.sequence_rule_projects import (
    CELL_SCALE_DIVISOR,
    COMMON_APERTURE,
    DISTINCT_DETECTOR,
    DISTINCT_SOURCE,
    stage_rule_project,
)

SL = 'experiment.instrument_profile.asym_fcj_sl'
DL = 'experiment.instrument_profile.asym_fcj_dl'


def test_sequence_fits_fcj_as_one_independent_aperture(tmp_path):
    project = edi.Project.load(stage_rule_project(tmp_path, 'fcj-common'))
    profile = project.experiments[0].instrument_profile
    assert (
        profile.asym_fcj_sl.free
        and profile.asym_fcj_dl.free
        and not profile.asym_fcj_dl.user_constrained
    ), 'The common-aperture input starts with both apertures Free and D/L independent'
    report = project.fit_sequence(givens={'subset': [SL, DL]})
    assert report['status'] == 'completed', 'The synthetic common-aperture sequence must complete'
    assert [row['path'] for row in report['parameters']] == [SL], (
        'Interchangeable FCJ apertures publish only the source aperture as a fit direction'
    )
    (stage,) = [row for row in report['stages'] if row['name'] == 'asymmetry']
    assert stage['status'] in {'accepted', 'reduced'} and stage['accepted'] == [SL], (
        'The asymmetry stage must accept the common aperture through its source direction'
    )
    assert stage['pair'] is None or {stage['pair']['first'], stage['pair']['second']} != {
        SL,
        DL,
    }, 'The interchange symmetry rules out a trial with both apertures free independently'
    assert [profile.asym_fcj_sl.value, profile.asym_fcj_dl.value] == pytest.approx(
        [COMMON_APERTURE, COMMON_APERTURE], abs=0.002
    ), 'Both apertures recover the positive common value used by the independent solver'
    assert report['relations_added'] and any(row['enabled'] for row in report['relations']), (
        'With a tied solution already fitting the data, the optional trial must keep the tie'
    )
    assert profile.asym_fcj_dl.user_constrained and not profile.asym_fcj_dl.free, (
        'The adopted FCJ equality sets D/L by a constraint and clears its Free flag'
    )
    assert profile.asym_fcj_sl.free and not profile.asym_fcj_sl.user_constrained, (
        'The source aperture remains the independent Free direction after adopting the tie'
    )


def test_sequence_leaves_a_distinct_detector_aperture_alone(tmp_path):
    project = edi.Project.load(stage_rule_project(tmp_path, 'fcj-distinct'))
    profile = project.experiments[0].instrument_profile
    report = project.fit_sequence(givens={'subset': [SL, DL]})
    assert report['status'] == 'completed' and [r['path'] for r in report['parameters']] == [SL], (
        'An independently entered D/L leaves S/L as the only fitted asymmetry direction'
    )
    assert profile.asym_fcj_dl.value == DISTINCT_DETECTOR and not report['relations_added'], (
        'Neither a fit nor an automatic relation may replace the explicitly different D/L'
    )
    assert profile.asym_fcj_sl.value == pytest.approx(DISTINCT_SOURCE, abs=0.002), (
        'S/L recovers the independent observation while the explicitly different D/L is held'
    )


def test_full_pattern_ties_the_separate_magnetic_cell_to_the_nuclear_scale(tmp_path):
    project = edi.Project.load(stage_rule_project(tmp_path, 'ceb6-full'))
    experiment = project.experiments[0]
    nuclear = experiment.linked_structures['ceb6']
    magnetic = experiment.linked_structures['ceb6_55_360']
    nuclear_path = 'experiment.linked_structures[ceb6].scale'
    magnetic_path = 'experiment.linked_structures[ceb6_55_360].scale'
    report = project.fit_sequence(givens={'subset': [nuclear_path, magnetic_path]})
    assert report['status'] == 'completed' and report['relations_added'], (
        'The full pattern must add a relation for the separate magnetic-only phase'
    )
    assert [row['path'] for row in report['parameters']] == [nuclear_path], (
        'The tied magnetic phase adds no independent intensity direction'
    )
    assert nuclear.scale.value != 3 and magnetic.scale.value == pytest.approx(
        nuclear.scale.value / CELL_SCALE_DIVISOR, rel=5e-5
    ), 'The magnetic scale follows the fitted nuclear scale at inverse multiplicity squared'
