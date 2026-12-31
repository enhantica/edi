"""Check sequence aperture and phase-scale policies with standalone crysta data."""

from zipfile import ZipFile

import edi
import pytest

from tests.fixtures.assistant_sequence.after_first_fit import check_what_follows
from tests.fixtures.assistant_sequence.sequence_rule_projects import (
    CELL_SCALE_DIVISOR,
    CERIA_STANDARD,
    COMMON_APERTURE,
    DISTINCT_DETECTOR,
    DISTINCT_SOURCE,
    stage_rule_project,
)

SL = 'experiment.instrument_profile.asym_fcj_sl'
DL = 'experiment.instrument_profile.asym_fcj_dl'

# Where the sequence ended when a fit did not yet follow the limits of the model.
STANDARD_WITHOUT_LIMITS = 4.6967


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
    check_what_follows(report)
    stage = report['stages'][0]
    assert stage['status'] in {'accepted', 'reduced'} and stage['accepted'] == [SL], (
        'The first fit must accept the common aperture through its source direction'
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


def test_magnetic_tie_only_run_does_not_repeat_a_saved_fit_note(tmp_path):
    def saved_members(archive):
        # Save As stamps the write, including a no-op copy.
        with ZipFile(archive) as project_zip:
            files = {file: project_zip.read(file) for file in project_zip.namelist()}
        files['project.edi'] = b'\n'.join(
            line
            for line in files['project.edi'].split(b'\n')
            if not line.startswith(b'_metadata.last_modified ')
        )
        return files

    project = edi.Project.load(stage_rule_project(tmp_path, 'ceb6-tie-only'))
    earlier = edi._edi._fit_notes_text(project)
    assert 'uncertainty of scale of ceb6' in earlier, (
        'The project records a fit with a note about the held nuclear scale'
    )

    before_refusal = tmp_path / 'before-refusal.edi.zip'
    after_refusal = tmp_path / 'after-refusal.edi.zip'
    project.save_as(before_refusal)
    report = project.fit_sequence(
        givens={'subset': ['experiment.linked_structures[ceb6_55_360].scale']}
    )
    assert (report['status'], report['reason'], report['project_restored']) == (
        'refused',
        'no_eligible_parameter',
        True,
    ), 'ADR-0171 leaves the magnetic scale alone when nothing else can be fitted'
    assert report['fits'] == report['steps'] == [] and report['reduced_chi_square'] is None, (
        'A tie-only report carries its empty steps list and no solver result'
    )
    assert not report['relations_added'], 'A refused tie-only run adds no relation'
    assert edi._edi._fit_notes_text(project) == earlier, (
        'The project still has the preceding fit and its note'
    )
    assert report['notes'] == [], 'The tie-only run must not publish the preceding fit note'
    project.save_as(after_refusal)
    assert saved_members(before_refusal) == saved_members(after_refusal), (
        'The tie-only refusal leaves all scientific records and fit notes unchanged'
    )

    # Use the same authored project and select the same single direction, with a fixed Gaussian
    # width that makes the pattern impossible to calculate. No solver fit can catch it first.
    invalid = edi.Project.load(stage_rule_project(tmp_path / 'invalid', 'ceb6-tie-only'))
    width = invalid.experiments[0].instrument_profile.broad_gauss_w
    width.value = -10.0
    width.free = False
    with pytest.raises(ValueError, match='has no Gaussian width'):
        invalid.analysis.calculate()
    original = tmp_path / 'original.edi.zip'
    after = tmp_path / 'after.edi.zip'
    invalid.save_as(original)
    scale = invalid.experiments[0].linked_structures['ceb6_55_360'].scale
    before = (scale.value, scale.free, scale.user_constrained)
    original_notes = edi._edi._fit_notes_text(invalid)
    refused = invalid.fit_sequence(
        givens={'subset': ['experiment.linked_structures[ceb6_55_360].scale']}
    )
    assert refused['status'] in {'refused', 'handed_back'} and refused['project_restored'], (
        'An unevaluable pattern cannot publish the magnetic relation alone'
    )
    assert not refused['relations_added'] and refused['fits'] == refused['steps'] == []
    assert refused['reduced_chi_square'] is None
    assert (scale.value, scale.free, scale.user_constrained) == before
    assert edi._edi._fit_notes_text(invalid) == original_notes
    invalid.save_as(after)

    assert saved_members(original) == saved_members(after), (
        'Neither relation declarations nor the previous saved fit can change'
    )


def test_measured_standard_keeps_its_lorentzian_term_and_fits_its_aperture(tmp_path):
    # The measured standard as it was fitted before the sample joined the example. The step of the
    # Lorentzian term used to be undone, because a held limit correlates two Gaussian terms. When
    # the limit did not exist yet, chi-square ended at 4.6967 and S/L brought no gain.
    project = edi.Project.load(stage_rule_project(tmp_path, CERIA_STANDARD))
    profile = project.experiments[0].instrument_profile
    aperture = profile.asym_fcj_sl
    assert aperture.value == 0.02 and aperture.free, (
        'The measured CeO₂ round-robin input supplies a positive Free S/L aperture'
    )
    report = project.fit_sequence()
    assert report['status'] == 'completed' and profile.broad_lorentz_y.free, (
        'A correlation that a held limit causes must not cost the Lorentzian term'
    )
    # Fitted when this was written: 0.01975(7). The width is twice its distance from 0.02.
    assert aperture.free and aperture.value == pytest.approx(0.02, abs=0.0005), (
        'The fitted S/L stays close to the measured aperture that the project supplies'
    )
    # With all three width terms fitted the pattern would end with a squared Gaussian width below
    # zero. W reaches the physical limit. U and V that fitted along it are held there too.
    width_path = 'experiment.instrument_profile.broad_gauss_{}'
    held = [row for row in report['held'] if row['rule'] == 'physical_check:width_gauss']
    assert sorted(row['path'] for row in held) == [width_path.format(term) for term in 'uvw'], (
        'The report names W and the two terms fitted along the same limit exactly once'
    )
    for row in held:
        parameter = getattr(profile, row['path'].rsplit('.', 1)[1])
        assert (
            not parameter.free
            and parameter.uncertainty is None
            and parameter.value == row['value']
        ), 'Every width held on the limit keeps its reported value without a free flag or s.u.'
    row = next(row for row in held if row['path'] == width_path.format('w'))
    assert row['value'] > row['fitted'], (
        'W is higher than fitted, because a width would be lost with less'
    )
    assert row['chi_square_fitted'] <= STANDARD_WITHOUT_LIMITS, (
        'The limits of the model may not make the sequence end higher than without them'
    )
    assert row['chi_square_held'] == report['reduced_chi_square'], 'It gives the end of the run'
    assert row['chi_square_held'] <= 1.01 * row['chi_square_fitted'], (
        'A width above zero costs no more than one percent'
    )


def test_an_aperture_at_its_best_value_stays_there(tmp_path):
    first = edi.Project.load(stage_rule_project(tmp_path / 'first', 'fcj-weak'))
    first.fit_sequence()
    fitted = first.experiments[0]
    supplied_value = fitted.instrument_profile.asym_fcj_sl.value
    assert supplied_value == pytest.approx(COMMON_APERTURE, rel=1e-5), (
        'The first sequence ends at the aperture the pattern was calculated with'
    )
    # From that end S/L has nothing left to gain; only the scale starts wrong.
    project = edi.Project.load(stage_rule_project(tmp_path / 'second', 'fcj-weak'))
    experiment = project.experiments[0]
    aperture = experiment.instrument_profile.asym_fcj_sl
    detector = experiment.instrument_profile.asym_fcj_dl
    aperture.value = detector.value = supplied_value
    scale, fitted_scale = (item.linked_structures[0].scale for item in (experiment, fitted))
    scale.value, scale.free = 1.3 * fitted_scale.value, True
    assert aperture.free, 'The second sequence starts with a positive Free S/L aperture'
    report = project.fit_sequence()
    assert scale.value == pytest.approx(fitted_scale.value, rel=1e-5), (
        'The second sequence must be adopted with its fitted scale'
    )
    assert report['status'] == 'completed' and not report['held'], 'Nothing is held'
    assert aperture.free and aperture.value == pytest.approx(supplied_value, rel=1e-5), (
        'The well determined S/L stays fitted at the value that was the best already'
    )
