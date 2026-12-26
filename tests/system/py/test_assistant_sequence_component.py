"""Force the joint stage to choose between pooled and per-bank improvement."""

import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.oracles import CASES

START = CASES / 'pd-neut-cwl_lbco-hrpt/project'
SCALE = 'experiments[hrpt].linked_structures[lbco].scale'
BACKGROUND = 'experiments[hrpt].background[3].intensity'


def mismatched_backgrounds(destination, displacement):
    shutil.copytree(START, destination)
    first = destination / 'experiments/hrpt.edi'
    original = first.read_text(encoding='utf-8')
    second = original.replace('data_hrpt', 'data_second', 1).replace(
        '\n3 50 160.0()\n', '\n3 50 160.0\n'
    )
    first.with_name('second.edi').write_text(second, encoding='utf-8')
    lines = original.splitlines()
    start = lines.index('_data.intensity_meas_su') + 1
    for index, line in enumerate(lines[start:], start=start):
        if line.strip():
            x, value, sigma = line.split()
            lines[index] = f'{x} {float(value) + displacement} {sigma}'
    first.write_text('\n'.join(lines) + '\n', encoding='utf-8')
    analysis = destination / 'analysis/analysis.edi'
    body = analysis.read_text(encoding='utf-8')
    body = body.replace('_fitting_mode.type single', '_fitting_mode.type joint').replace(
        '_alias.parameter_unique_name\n',
        '_alias.parameter_unique_name\nu hrpt.background.3.intensity\n'
        'v second.background.3.intensity\n',
    )
    analysis.write_text(
        body.replace(
            '_constraint.expression\n', '_constraint.expression\nbackground_tie "v = u"\n'
        ),
        encoding='utf-8',
    )
    return edi.Project.load(destination)


def background_trial(tmp_path, displacement):
    control = mismatched_backgrounds(tmp_path / 'control', displacement)
    baseline = control.fit_sequence(givens={'subset': [SCALE]})
    assert baseline['status'] == 'completed' and {
        row['path'] for row in baseline['parameters']
    } == {SCALE}, 'The counterfactual must start at the accepted scale-only fit'
    # The ordinary fitter measures the background trial without the sequence veto.
    control.experiments['hrpt'].background[2].intensity.free = True
    fitted = control.analysis.fit()
    before = {bank['name']: bank['chi_square'] for bank in baseline['banks']}
    after = {bank.name: bank.chi_square for bank in fitted.banks}
    return before, after, baseline['reduced_chi_square'], fitted.reduced_chi_square


def assert_background_published(report, before):
    stage = next(
        (row for row in report['stages'] if row['name'] == 'background' and row['tried']), None
    )
    assert report['status'] == 'completed' and stage and stage['accepted'] == [BACKGROUND], (
        'A pooled objective gain within the bank allowance must publish the background stage'
    )
    assert {row['path'] for row in report['parameters']} == {SCALE, BACKGROUND}, (
        'The accepted background fit must keep both fitted directions'
    )
    assert sum(bank['chi_square'] for bank in report['banks']) < sum(before.values()), (
        'The accepted unit-weight fit must lower the summed chi-square'
    )


def test_pooled_gain_can_publish_bank_degradation_within_two_percent(tmp_path):
    displacement = 10
    before, after, _, _ = background_trial(tmp_path, displacement)
    rise = after['second'] - before['second']
    assert sum(after.values()) < sum(before.values()) and 1 < rise <= 0.02 * before['second'], (
        'The control must improve summed chi-square with a rise inside the bank allowance'
    )
    assert after['hrpt'] <= before['hrpt'], 'The other bank must also satisfy the allowance'

    project = mismatched_backgrounds(tmp_path / 'project', displacement)
    report = project.fit_sequence(givens={'subset': [SCALE, BACKGROUND]})
    assert_background_published(report, before)


def test_pooled_gain_cannot_publish_bank_degradation_above_two_percent(tmp_path):
    # Large enough that the best scale and background together raise the second bank by more than
    # its two percent. At 15 the true minimum raises it by 0.6 percent only.
    displacement = 45
    before, after, _, _ = background_trial(tmp_path, displacement)
    rise = after['second'] - before['second']
    assert sum(after.values()) < sum(before.values()) and 0.02 * before[
        'second'
    ] < rise <= 0.02 * sum(before.values()), (
        'The control must cross its own bank allowance while improving summed chi-square'
    )
    assert after['hrpt'] <= before['hrpt'], 'The other bank must also satisfy the allowance'

    project = mismatched_backgrounds(tmp_path / 'project', displacement)
    original = project.experiments['hrpt'].background[2].intensity.value
    report = project.fit_sequence(givens={'subset': [SCALE, BACKGROUND]})
    (stage,) = [row for row in report['stages'] if row['name'] == 'background']
    assert (
        stage['status'] == 'handed_back'
        and stage['reason'] == 'check_failed:component_degraded:second'
        and stage['tried'] == [BACKGROUND]
        and stage['accepted'] == []
    ), 'The stage must refuse the named bank rise and adopt none of the trial parameters'

    closing = report['one_fit']
    # The 2026-12-21 09:20 ruling applies the per-dataset allowance to closing fits.
    assert report['status'] == 'handed_back' and report['reason'] == stage['reason'], (
        'The sequence must keep the stage hand-back when the closing comparison fails its check'
    )
    assert (
        closing['status'] == 'rejected'
        and closing['reason'] == stage['reason']
        and set(closing['tried']) == {BACKGROUND, SCALE}
        and closing['accepted'] == []
    ), 'The closing fit must report the same bank veto and adopt neither trial direction'
    assert closing['weighted_sum_of_squares'] < sum(before.values()), (
        'The rejected closing fit must witness a pooled gain that cannot override the bank veto'
    )
    assert {row['path'] for row in report['parameters']} == {SCALE}, (
        'Only the last accepted scale direction may be published after the veto'
    )
    assert {row['name']: row['chi_square'] for row in report['banks']} == pytest.approx(before), (
        'Both published bank residuals must match the accepted scale-only checkpoint'
    )
    background = project.experiments['hrpt'].background[2].intensity
    assert background.value == original and not background.free, (
        'The rejected closing fit must leave the background at its original value and held'
    )


def test_joint_stage_accepts_a_summed_gain_despite_a_reduced_chi_square_rise(tmp_path):
    # The minimum is that of a linear least-squares problem in one scale and the tied background,
    # solved with numpy for -17 as well: 304476.298 with the background at 162.918. From -17 the
    # gain is still large enough to lower reduced chi-square too; at -18 it is not.
    displacement = -18
    before, after, prior_chi, trial_chi = background_trial(tmp_path, displacement)
    assert sum(after.values()) < sum(before.values()) and trial_chi > prior_chi, (
        'The control must lower the summed objective while reduced chi-square rises'
    )
    # At the minimum of the sum the first bank pays a little for the second: 19 of 84151.
    assert all(after[bank] <= 1.02 * old for bank, old in before.items()), (
        'No bank may rise above its two percent, so the bank allowance admits this trial'
    )

    project = mismatched_backgrounds(tmp_path / 'project', displacement)
    report = project.fit_sequence(givens={'subset': [SCALE, BACKGROUND]})
    assert_background_published(report, before)
    assert report['reduced_chi_square'] > prior_chi, (
        'The reported reduced chi-square may rise when the fit gains a free direction'
    )
