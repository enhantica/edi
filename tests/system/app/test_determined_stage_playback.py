"""Observe the owner's determined-term and single-release rules on the real Fit button."""

import json

import pytest

from tests.fixtures.assistant_sequence.determined_terms import (
    LORENTZ_Y,
    SCALE,
    X,
    Y,
    determined_pattern,
)
from tests.system.app.test_visible_staged_fit import (
    FINAL_SNAPSHOT,
    FIT_CONTROL,
    LOG,
    UNDO_CONTROL,
    await_playback,
    control_name,
    native,
    settle,
    shown_fit,
    submit,
    visible_held_selection,
    visible_pair,
    watch_script,
)

TRIAL_VALUES = """
    watch.log.trialEnds = {};
    project.fit.runningChanged.connect(() => {
        if (project.fit.running) return;
        const fits = watch.log.clicks.length;
        Qt.callLater(() => {
            if (watch.log.clicks.length === fits && !project.fit.running)
                watch.log.trialEnds[fits] = parameterValues();
        });
    });
"""


@pytest.fixture(scope='module')
def profile_playbacks(tmp_path_factory):
    root = tmp_path_factory.mktemp('determined-profile-playbacks')
    playbacks = {}
    for kind, subset in (('zero', [SCALE, X]), ('release', [SCALE, X, Y])):
        folder = root / kind
        project = determined_pattern(folder / 'project', kind)
        with shown_fit(folder, project, subset) as actor:
            observer = (
                watch_script('retry', [X, SCALE], interruption=TRIAL_VALUES)
                if kind == 'zero'
                else watch_script('presses')
            )
            assert native.qml(actor, observer), (
                'Observe the actual Free flags and values before the visible Fit clicks'
            )
            submit(actor)
            settle(actor)
            await_playback(
                actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
            )
            trace = native.qml(actor, LOG)
            if kind == 'zero':
                trace['final'] = native.qml(actor, FINAL_SNAPSHOT)
            work = json.loads(native.qml(actor, 'Session.assistant.workReportDocument()'))
        playbacks[kind] = trace, work['observations']['ui']
    return playbacks


def test_the_undetermined_width_is_held_at_zero_and_retried_without_undo(profile_playbacks):
    trace, ui = profile_playbacks['zero']
    clicks = trace['clicks']
    trial = next((i for i, row in enumerate(clicks) if X in row['free']), None)
    assert trial is not None and trial + 5 < len(clicks), (
        'X needs its held retry, scale check, second attempt, scale fit and last question'
    )
    retry = clicks[trial + 1]
    assert retry['visible'] and retry['pointer'] and SCALE in retry['free'], (
        'The follow-up Fit must visibly fit the independently determined scale'
    )
    assert X not in retry['free'] and retry['values'][X] == 0, (
        'The retry must start with the undetermined X fixed at its neutral value of zero'
    )
    trial_end = trace['trialEnds'].get(str(trial + 1))
    assert trial_end and 0 < trial_end[X] != clicks[trial]['values'][X], (
        'The first fit moved the positive Lorentzian value before the retry held it'
    )
    assert retry['values'][SCALE] == trial_end[SCALE] != clicks[trial]['values'][SCALE], (
        'The retry keeps the scale fitted on the first attempt'
    )
    published = trace['results'].get(str(trial + 1))
    assert published and retry['values'] == (published['values'] | {X: 0}), (
        'The retry keeps the published trial end values other than the width it holds'
    )
    assert set(retry['free']) == set(clicks[trial]['free']) - {X}, (
        'The retry clears only the Free flag for X'
    )
    events = [i for i, row in enumerate(ui) if control_name(row) == FIT_CONTROL]
    retry_event = 2 * trial + 2
    assert len(events) >= 2 * (trial + 6) and visible_pair([
        ui[i] for i in events[retry_event : retry_event + 2]
    ]), 'The follow-up Fit needs its visible delivered attempt and completion'
    before_retry = ui[events[retry_event - 1] + 1 : events[retry_event]]
    assert visible_held_selection(before_retry, trace['freeClicks'], trial + 1, X), (
        'One visible click clears the Free box for X without any intervening Undo'
    )
    edits = [
        row
        for row in before_retry
        if control_name(row).startswith('parameters.free.')
        or control_name(row).endswith('.popup.value')
    ]
    assert len(edits) == 4 and (
        control_name(edits[0]).startswith('parameters.free.')
        and control_name(edits[2]).endswith('.popup.value')
        and visible_pair(edits[:2])
        and visible_pair(edits[2:])
    ), 'The real Free box is cleared and the real value field goes to zero before the retry'
    check_width_undos(trace, ui, events, trial)

    for offset, terms, purpose in (
        (2, [SCALE], 'The restart first checks the scale alone'),
        (3, sorted([SCALE, X]), 'The second attempt releases X and scale together'),
        (4, [SCALE], 'The next fit confirms the restored scale with X held'),
        (5, sorted([SCALE, X]), 'The held X is asked once more at the end'),
    ):
        click = clicks[trial + offset]
        assert click['visible'] and click['pointer'] and click['free'] == terms, purpose
        first_event = 2 * (trial + offset)
        assert visible_pair([ui[i] for i in events[first_event : first_event + 2]]), (
            f'{purpose} with a delivered Fit attempt and completion'
        )
    final = trace['final']
    # The fixture authors the width and scale and adds measurement errors of about one sigma.
    assert final['values'][X] == 0 and X not in final['free'], 'X stays held at exactly zero'
    assert final['values'][Y] == LORENTZ_Y, 'The independently authored Y is preserved'
    assert final['values'][SCALE] == pytest.approx(9, abs=0.0005), (
        'The final scale agrees with the authored scale to three decimals'
    )
    assert final['chi'].rsplit('→', 1)[-1].strip() == '1.00', (
        'The final reduced chi-square is 1.00'
    )


def check_width_undos(trace, ui, events, trial):
    # Restarting from the project and restoring the kept fit are separate steps. At the end the
    # held term is asked once more (ADR-0171 rule 12), and that fit is taken back as well.
    undos = trace['undoClicks']
    assert [(undo['afterFits'], undo['pointer']) for undo in undos] == [
        (trial + 2, True),
        (trial + 4, True),
        (trial + 6, True),
    ], 'Three toolbar Undo clicks restore the starting values and then the kept result twice'
    opening = trace['openingValues']
    kept = trace['results'].get(str(trial + 2))
    assert kept and kept['values'][X] == 0 and kept['values'][SCALE] != opening[SCALE], (
        'The held retry publishes a kept state distinct from the opening model'
    )
    confirmed = trace['results'].get(str(trial + 5))
    assert confirmed and confirmed['values'][X] == 0, (
        'The scale fit before the last question is kept'
    )
    for undo, expected, purpose in (
        (undos[0], opening, 'The restart Undo restores the opening values before fitting scale'),
        (undos[1], kept['values'], 'The second Undo restores the first kept fit before refitting'),
        (undos[2], confirmed['values'], 'The third Undo takes the last question back'),
    ):
        after_fits = undo['afterFits']
        following = events[2 * after_fits] if 2 * after_fits < len(events) else None
        gap = ui[events[2 * after_fits - 1] + 1 : following]
        reported = [row for row in gap if control_name(row) == UNDO_CONTROL]
        assert visible_pair(reported, enabled_at_start=False), purpose
        assert undo['values'] == expected, purpose


def test_both_lorentzian_directions_are_first_released_in_one_fit_click(profile_playbacks):
    # What is ticked is fitted together first. A term is fitted alone only where that fails.
    trace, _ = profile_playbacks['release']
    clicks = trace['clicks']
    first_release = {
        path: next((index for index, row in enumerate(clicks) if path in row['free']), None)
        for path in (X, Y)
    }
    assert first_release == {X: 0, Y: 0}, (
        f'The first visible Fit click releases both Lorentzian terms. Read {first_release}'
    )
    assert SCALE in clicks[0]['free'], 'It fits the ticked scale with them'
    assert clicks[0]['visible'] and clicks[0]['pointer'], (
        'The first release must be followed by a real visible Fit press'
    )
