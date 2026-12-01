"""Force the joint stage to choose between pooled and per-bank improvement."""

import shutil

import edi

from tests.fixtures.assistant_sequence.oracles import CASES

START = CASES / 'pd-neut-cwl_lbco-hrpt/project'
SCALE = 'experiments[hrpt].linked_structures[lbco].scale'
BACKGROUND = 'experiments[hrpt].background[3].intensity'


def mismatched_backgrounds(destination):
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
            lines[index] = f'{x} {float(value) + 20} {sigma}'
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


def test_pooled_gain_cannot_publish_a_stage_that_degrades_a_bank(tmp_path):
    project = mismatched_backgrounds(tmp_path / 'project')
    background = project.experiments['hrpt'].background[2].intensity
    original = background.value
    report = project.fit_sequence(givens={'subset': [SCALE, BACKGROUND]})
    assert report['status'] == 'handed_back' and not report['project_restored'], (
        'The bank refusal must preserve the preceding accepted scale fit'
    )
    assert report['reason'] == 'check_failed:component_degraded:second', (
        'The hand-back must name the bank whose weighted residual rose'
    )
    assert {row['path'] for row in report['parameters']} == {SCALE}, (
        'Only the accepted scale stage may publish free parameters'
    )
    assert background.value == original and not background.free, (
        'The rejected background stage must restore its value and free flag'
    )
    # Try the vetoed direction through the ordinary fitter. This disposable copy is the
    # counterfactual for the component guard, with exactly the same observations and relation.
    before = {bank['name']: bank['chi_square'] for bank in report['banks']}
    background.free = True
    trial = project.analysis.fit()
    after = {bank.name: bank.chi_square for bank in trial.banks}
    assert sum(after.values()) < sum(before.values()) and after['second'] > before['second'], (
        'The control must exercise a real pooled improvement that makes the second bank worse'
    )
