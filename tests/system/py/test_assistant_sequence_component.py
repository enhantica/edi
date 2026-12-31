"""Force the joint stage to choose between pooled and per-bank improvement."""

import shutil

import edi
import numpy as np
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
    stage = report['stages'][0]
    assert report['status'] == 'completed' and set(stage['accepted']) == {SCALE, BACKGROUND}, (
        'A gain of the sum with each dataset inside its allowance is accepted in the first fit'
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


def dataset_sums(project):
    """Return the weighted sum of squares of each dataset at the project's present values."""
    project.analysis.calculate()
    sums = {}
    for bank in project.experiments:
        measured, su, calculated = (
            np.asarray(column)
            for column in (
                bank.data.intensity_meas,
                bank.data.intensity_meas_su,
                bank.data.intensity_calc,
            )
        )
        sums[bank.name] = float(np.sum(((measured - calculated) / su) ** 2))
    return sums


def groups_by_plain_fits(project):
    """Fit the background, then the scale beside it, and keep a step that no dataset pays for.

    A dataset may rise by two percent above the lowest value it had at the start or in a step that
    was kept. Return what each step came to, the values that were kept and their sums.
    """
    bank = project.experiments['hrpt']
    terms = {
        BACKGROUND: bank.background[2].intensity,
        SCALE: bank.linked_structures['lbco'].scale,
    }
    for term in [term for term in project.parameters if term.free]:
        term.free = False
    sums = dataset_sums(project)
    lowest, kept, steps = dict(sums), [], {}
    for path, term in terms.items():
        before = [other.value for other in terms.values()]
        term.free = True
        fitted = {row.name: row.chi_square for row in project.analysis.fit().banks}
        good = all(value <= 1.02 * lowest[name] for name, value in fitted.items())
        steps[path] = (good, fitted)
        if good:
            kept.append(path)
            sums = fitted
            lowest = {name: min(value, lowest[name]) for name, value in fitted.items()}
        else:
            term.free = False
            for other, value in zip(terms.values(), before, strict=True):
                other.value = value
    return steps, kept, {path: term.value for path, term in terms.items()}, sums


@pytest.mark.parametrize(
    ('displacement', 'kept'),
    [
        # The background alone costs the second dataset 1.4 percent. The scale beside it would
        # bring that to 2.5 percent, in two steps that are both below two.
        pytest.param(45, [BACKGROUND], id='two-small-steps'),
        # The background alone already costs more than two percent.
        pytest.param(60, [SCALE], id='one-large-step'),
    ],
)
def test_no_dataset_pays_more_than_two_percent_for_the_sum(tmp_path, displacement, kept):
    start = dataset_sums(mismatched_backgrounds(tmp_path / 'start', displacement))
    together = mismatched_backgrounds(tmp_path / 'together', displacement)
    bank = together.experiments['hrpt']
    for term in [term for term in together.parameters if term.free]:
        term.free = False
    bank.background[2].intensity.free = bank.linked_structures['lbco'].scale.free = True
    both = {row.name: row.chi_square for row in together.analysis.fit().banks}
    assert sum(both.values()) < sum(start.values()) and both['second'] > 1.02 * start['second'], (
        'Both terms together lower the sum at the cost of the second dataset'
    )
    control = mismatched_backgrounds(tmp_path / 'control', displacement)
    _, expected, values, sums = groups_by_plain_fits(control)
    assert expected == kept, 'Plain fits keep this one of the two'

    project = mismatched_backgrounds(tmp_path / 'project', displacement)
    report = project.fit_sequence(givens={'subset': [SCALE, BACKGROUND]})
    first = report['stages'][0]
    assert (first['name'], first['status'], first['accepted']) == ('first_fit', 'undone', []), (
        'The fit of both is taken back'
    )
    assert first['reason'] == 'check_failed:component_degraded:second', 'It names the dataset'
    assert (report['status'], report['reason']) == ('completed', 'ticked_groups'), (
        'The run ends with what the groups kept'
    )
    assert [row['path'] for row in report['parameters']] == kept, 'Only this one is fitted'
    ended = {row['name']: row['chi_square'] for row in report['banks']}
    assert ended == pytest.approx(sums, rel=1e-6), 'Each dataset ends where the plain fits do'
    bank = project.experiments['hrpt']
    assert bank.background[2].intensity.value == pytest.approx(values[BACKGROUND], rel=1e-5), (
        'The background is that of the plain fits'
    )
    assert bank.linked_structures['lbco'].scale.value == pytest.approx(values[SCALE], rel=1e-5), (
        'So is the scale'
    )
