"""Observe the owner's determined-term and single-release rules on the real Fit button."""

import json

import pytest

from tests.fixtures.assistant_sequence.determined_terms import SCALE, X, Y, determined_pattern
from tests.system.app.test_visible_staged_fit import (
    FIT_CONTROL,
    LOG,
    UNDO_CONTROL,
    await_playback,
    control_name,
    native,
    settle,
    shown_fit,
    submit,
    visible_pair,
    visible_selection_after_undo,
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
            observer = watch_script('retry', [X]) if kind == 'zero' else watch_script('presses')
            assert native.qml(actor, observer), (
                'Observe the actual Free flags and values before the visible Fit clicks'
            )
            submit(actor)
            settle(actor)
            await_playback(
                actor, lambda host: host.command('messages_probe')['ui']['state'] == 'idle'
            )
            trace = native.qml(actor, LOG)
            work = json.loads(native.qml(actor, 'Session.assistant.workReportDocument()'))
        playbacks[kind] = trace, work['observations']['ui']
    return playbacks


def test_the_undetermined_positive_width_is_undone_held_at_zero_and_refitted(profile_playbacks):
    trace, ui = profile_playbacks['zero']
    clicks = trace['clicks']
    trial = next((i for i, row in enumerate(clicks) if X in row['free']), None)
    assert trial is not None and trial + 1 < len(clicks), (
        'The Lorentzian X trial needs an actual next Fit click with its weak term held'
    )
    retry = clicks[trial + 1]
    assert retry['visible'] and retry['pointer'] and SCALE in retry['free'], (
        'The follow-up Fit must visibly fit the independently determined scale'
    )
    assert X not in retry['free'] and retry['values'][X] == 0, (
        'The retry must start with the undetermined X fixed at its neutral value of zero'
    )
    events = [i for i, row in enumerate(ui) if control_name(row) == FIT_CONTROL]
    assert len(events) >= 2 * (trial + 2) and visible_pair([
        ui[i] for i in events[2 * trial + 2 : 2 * trial + 4]
    ]), 'The follow-up Fit needs its visible delivered attempt and completion'
    gap = ui[events[2 * trial + 1] + 1 : events[2 * trial + 2]]
    undo = [row for row in gap if control_name(row) == UNDO_CONTROL]
    assert [row for row in trace['undoClicks'] if row['afterFits'] == trial + 1] == [
        {'afterFits': trial + 1, 'pointer': True}
    ], 'The armed Undo button receives one real pointer click between the trial and the retry'
    assert visible_selection_after_undo(gap, undo), (
        'Undo must complete before the visible Free edit that holds X for its refit'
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
