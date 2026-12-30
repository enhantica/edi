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


@pytest.fixture(scope='module')
def profile_playbacks(tmp_path_factory):
    root = tmp_path_factory.mktemp('determined-profile-playbacks')
    playbacks = {}
    for kind, subset in (('zero', [SCALE, X]), ('release', [SCALE, X, Y])):
        folder = root / kind
        project = determined_pattern(folder / 'project', kind)
        with shown_fit(folder, project, subset) as actor:
            observer = watch_script('retry' if kind == 'zero' else 'presses')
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
    assert trial is not None and trial + 2 < len(clicks), (
        'The Lorentzian X trial needs a held retry followed by a scale check'
    )
    retry = clicks[trial + 1]
    assert retry['visible'] and retry['pointer'] and SCALE in retry['free'], (
        'The follow-up Fit must visibly fit the independently determined scale'
    )
    assert X not in retry['free'] and retry['values'][X] == 0, (
        'The retry must start with the undetermined X fixed at its neutral value of zero'
    )
    published = trace['results'].get(str(trial + 1))
    assert published and published['values'][SCALE] != clicks[trial]['values'][SCALE], (
        'The trial must publish a fitted scale distinct from the opening value'
    )
    assert retry['values'] == (published['values'] | {X: 0}), (
        'The retry keeps the trial end values other than the width it holds'
    )
    assert set(retry['free']) == set(clicks[trial]['free']) - {X}, (
        'The retry clears only the Free flag for X'
    )
    events = [i for i, row in enumerate(ui) if control_name(row) == FIT_CONTROL]
    assert len(events) >= 2 * (trial + 3) and visible_pair([
        ui[i] for i in events[2 * trial + 2 : 2 * trial + 4]
    ]), 'The follow-up Fit needs its visible delivered attempt and completion'
    gap = ui[events[2 * trial + 1] + 1 : events[2 * trial + 2]]
    assert visible_held_selection(gap, trace['freeClicks'], trial + 1, X), (
        'One visible click clears the Free box for X without any intervening Undo'
    )
    assert trace['undoClicks'] == [{'afterFits': trial + 2, 'pointer': True}], (
        'The armed Undo button receives its only pointer click after the retry'
    )
    after_retry = ui[events[2 * trial + 3] + 1 : events[2 * trial + 4]]
    undo = [row for row in after_retry if control_name(row) == UNDO_CONTROL]
    assert visible_pair(undo, enabled_at_start=False), (
        'The retry completes before the delivered Undo, then the scale check starts'
    )
    scale_check = clicks[trial + 2]
    assert scale_check['visible'] and scale_check['pointer'] and scale_check['free'] == [SCALE], (
        'The next visible Fit checks the scale alone'
    )
    assert visible_pair([ui[i] for i in events[2 * trial + 4 : 2 * trial + 6]]), (
        'The scale check needs its visible delivered attempt and completion'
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
