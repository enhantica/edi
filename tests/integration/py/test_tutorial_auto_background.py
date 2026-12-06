"""Owner fd75d9139: automatic-background teaching spans CWL, TOF and all interfaces."""

import re

import pytest

from tests.integration.py.test_tutorial_docs_presentation import authored_lessons
from tests.integration.py.test_tutorial_fit_stages import lesson_cards
from tools.docs.lesson_pages import page


def command_background_lesson(written):
    if not re.search(r'_background_estimate.mode\s+auto', written):
        return False
    methods = re.findall(r'_background_estimate.method\s+(\w+)', written)
    if methods:
        return all(method in {'auto', 'arpls', 'snip', 'fabc'} for method in methods)
    return bool(re.search(r'\barPLS\b', written))


def app_background_lesson(steps):
    fits = [
        index for index, step in enumerate(steps) if step.get('target') == 'statusBar.fit.button'
    ]
    return bool(fits) and any(
        step.get('target') == 'background.estimate'
        and step.get('check') == 'background-estimated:'
        and index < min(fits)
        for index, step in enumerate(steps)
    )


def test_cwl_and_tof_cases_teach_the_same_auto_background_on_every_interface():
    records = {
        record['id']: record for section in authored_lessons().values() for record in section
    }
    record = records['3.7']
    assert record['interfaces'] == ['app', 'python', 'cli'], (
        'The CWL and TOF background lesson reaches all three declared interfaces'
    )
    assert [row['case'] for row in record['start']['cases']] == [
        'pd-neut-cwl_hs-hrpt',
        'pd-neut-tof_cecoal-polaris',
    ], 'The lesson compares CWL background estimates, then fits the supplied TOF background'
    observed = [
        (card['target'], card.get('check'))
        for card in lesson_cards('3.7')
        if card.get('target')
        in {'statusBar.fit.button', 'background.estimate', 'chart.view.residual'}
    ]
    assert observed == [
        ('statusBar.fit.button', 'fit-done'),
        ('background.estimate', 'background-estimated:points=5,model=ignore'),
        ('background.estimate', 'background-estimated:points=5,model=subtract'),
        ('statusBar.fit.button', 'fit-done'),
        ('chart.view.residual', None),
    ], 'The App uses one fitted CWL pattern and reads the residual after the TOF fit'

    steps = record['steps']
    python = '\n'.join(step['python'] for step in steps)
    cli = page(record, 'cli', records)
    for written, markers, fits in (
        (
            python,
            (
                'project.analysis.fit()',
                'estimate.n_points = 5',
                "estimate.use_model = 'ignore'",
                'project.calculate()',
                "estimate.use_model = 'subtract'",
                'polaris.analysis.fit()',
                "polaris.display.pattern('polaris')",
            ),
            r'\.analysis\.fit\(',
        ),
        (
            cli,
            (
                'python -m edi fit hs',
                '_background_estimate.n_points 5',
                '_background_estimate.use_model ignore',
                'python -m edi calc hs --report human',
                'cp -r hs hs_subtract',
                '_background_estimate.use_model subtract',
                'python -m edi calc hs_subtract --report human',
                'python -m edi fit polaris',
                'residual %.0f',
            ),
            r'python -m edi fit (?:hs|hs_subtract|polaris)\b',
        ),
    ):
        positions = [written.find(marker) for marker in markers]
        assert positions == sorted(set(positions)) and positions[0] >= 0, (
            'The rendered commands preserve the shared fitted pattern and study the TOF residual'
        )
        assert len(re.findall(fits, written)) == 2, (
            'The comparison uses exactly one CWL fit and one TOF fit'
        )


@pytest.mark.parametrize(
    'damage',
    ['no-mode', 'unknown-method', 'no-method-lesson', 'no-action', 'no-check', 'late-estimate'],
)
def test_background_teaching_observer_reaches_the_real_action_and_refuses_escapes(damage):
    written = (
        '_background_estimate.mode auto\nThe default arPLS method estimates the background.\n'
    )
    steps = [
        {'target': 'background.estimate', 'check': 'background-estimated:'},
        {'target': 'statusBar.fit.button'},
    ]
    assert command_background_lesson(written) and app_background_lesson(steps), (
        'Background teaching observer reaches the real action and refuses escapes.'
    )
    if damage == 'no-mode':
        assert not command_background_lesson(
            written.replace('_background_estimate.mode auto', '')
        ), 'Background teaching observer reaches the real action and refuses escapes.'
    elif damage == 'unknown-method':
        assert not command_background_lesson(written + '_background_estimate.method foreign\n'), (
            'Background teaching observer reaches the real action and refuses escapes.'
        )
    elif damage == 'no-method-lesson':
        assert not command_background_lesson(written.replace('arPLS', 'foreign')), (
            'Background teaching observer reaches the real action and refuses escapes.'
        )
    elif damage == 'no-action':
        assert not app_background_lesson([{'text': 'automatic background arPLS'}, steps[1]]), (
            'Background teaching observer reaches the real action and refuses escapes.'
        )
    elif damage == 'no-check':
        assert not app_background_lesson([{'target': 'background.estimate'}, steps[1]]), (
            'Background teaching observer reaches the real action and refuses escapes.'
        )
    else:
        assert not app_background_lesson(list(reversed(steps))), (
            'Background teaching observer reaches the real action and refuses escapes.'
        )
