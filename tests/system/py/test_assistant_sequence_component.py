"""Force the joint stage to choose between pooled and per-bank improvement."""

import shutil

import edi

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


def assert_background_rollback(project, report, original):
    assert report['status'] == 'handed_back' and not report['project_restored'], (
        'The rejected background stage must preserve the preceding accepted scale fit'
    )
    assert report['stages'][-1]['tried'] == [BACKGROUND], (
        'The background trial must reach the stage check before it is undone'
    )
    assert {row['path'] for row in report['parameters']} == {SCALE}, (
        'Only the accepted scale stage may publish free parameters'
    )
    background = project.experiments['hrpt'].background[2].intensity
    assert background.value == original and not background.free, (
        'The rejected background stage must restore its value and free flag'
    )


def test_pooled_gain_can_publish_bank_degradation_within_two_percent(tmp_path):
    displacement = 10
    before, after, prior_chi, trial_chi = background_trial(tmp_path, displacement)
    rise = after['second'] - before['second']
    assert trial_chi < prior_chi and 1 < rise <= 0.02 * before['second'], (
        'The control must improve pooled reduced chi square with a rise inside the bank allowance'
    )
    assert after['hrpt'] <= before['hrpt'], 'The other bank must also satisfy the allowance'

    project = mismatched_backgrounds(tmp_path / 'project', displacement)
    report = project.fit_sequence(givens={'subset': [SCALE, BACKGROUND]})
    stage = next(
        (row for row in report['stages'] if row['name'] == 'background' and row['tried']), None
    )
    assert report['status'] == 'completed' and stage and stage['accepted'] == [BACKGROUND], (
        'An allowed bank rise must let the improving background stage publish'
    )
    assert stage['chi_square_after'] < stage['chi_square_before'] and {
        row['path'] for row in report['parameters']
    } == {SCALE, BACKGROUND}, (
        'The accepted background fit must lower pooled reduced chi square and keep both directions'
    )


def test_pooled_gain_cannot_publish_bank_degradation_above_two_percent(tmp_path):
    displacement = 15
    before, after, prior_chi, trial_chi = background_trial(tmp_path, displacement)
    rise = after['second'] - before['second']
    assert trial_chi < prior_chi and 0.02 * before['second'] < rise <= 0.02 * sum(
        before.values()
    ), 'The control must cross the allowance for its own bank while improving the pooled objective'
    assert after['hrpt'] <= before['hrpt'], 'The other bank must also satisfy the allowance'

    project = mismatched_backgrounds(tmp_path / 'project', displacement)
    original = project.experiments['hrpt'].background[2].intensity.value
    report = project.fit_sequence(givens={'subset': [SCALE, BACKGROUND]})
    assert report['reason'] == 'check_failed:component_degraded:second', (
        'A bank rise above two percent must name the bank and veto the stage'
    )
    assert_background_rollback(project, report, original)


def test_joint_stage_vetoes_a_rise_in_pooled_reduced_chi_square(tmp_path):
    displacement = -17
    before, after, prior_chi, trial_chi = background_trial(tmp_path, displacement)
    assert sum(after.values()) < sum(before.values()) and trial_chi > prior_chi, (
        'The control must lower raw residuals but raise pooled reduced chi square'
    )
    assert all(after[bank] <= old for bank, old in before.items()), (
        'Both banks must improve so the reduced objective alone can veto this trial'
    )

    project = mismatched_backgrounds(tmp_path / 'project', displacement)
    original = project.experiments['hrpt'].background[2].intensity.value
    report = project.fit_sequence(givens={'subset': [SCALE, BACKGROUND]})
    assert report['reason'] == 'objective_rose', (
        'A rise in pooled reduced chi square must veto the stage even when both banks improve'
    )
    assert_background_rollback(project, report, original)
