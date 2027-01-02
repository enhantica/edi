"""Replay the captured ChatGPT exchanges through the real desktop assistant.

Where a recorded-end.json lies beside a recording, its numbers are regression pins: edi's own
fit from the recording's start, no independent reference. The recording itself stays unchanged
as the record of the live conversation.
"""

import os
from difflib import unified_diff
from itertools import zip_longest

import pytest

from tests.fixtures.assistant_sequence.oracles import FAMILIES
from tests.integration.app.assistant_sequence_replay import replay_fit_reply
from tests.system.app.test_assistant_sequence_replay import assert_displayed
from tests.system.py.test_assistant_sequence_recordings import (
    compare,
    compare_archived_report,
    compare_archived_table,
    fit_capture_directly,
    load_chatgpt_recording,
    prepare_chatgpt_project,
    recorded_end,
)

pytestmark = pytest.mark.skipif(os.name == 'nt', reason='The offline peers use shell launchers')


@pytest.fixture(scope='module', params=tuple(FAMILIES))
def native_capture_replays(request, tmp_path_factory):
    case = request.param
    path = tmp_path_factory.mktemp(case)
    source = prepare_chatgpt_project(case, path / case)
    capture, arguments, table = load_chatgpt_recording(case, source)
    with pytest.MonkeyPatch.context() as environment:
        reply, rendered = replay_fit_reply(
            path, environment, 'chatgpt', source, arguments, capture=capture
        )
    # What the engine test compares with too: the recording's end, or the pinned later one.
    return case, reply, rendered, source, arguments, *recorded_end(case, capture['report'], table)


def test_chatgpt_capture_reaches_the_real_adapter(native_capture_replays):
    _, reply, _, _, _, _, archived_table = native_capture_replays
    compare_archived_table(archived_table, reply['report_table'])


def test_chatgpt_capture_matches_archived_report(native_capture_replays):
    _, reply, _, _, _, archived_report, _ = native_capture_replays
    compare_archived_report(archived_report, reply['report'])


def report_differences(expected, observed, path='report'):
    if isinstance(expected, dict) and isinstance(observed, dict):
        for field in sorted(expected.keys() - observed.keys()):
            yield f'{path}.{field}: missing (engine {expected[field]!r})'
        for field in sorted(observed.keys() - expected.keys()):
            yield f'{path}.{field}: unexpected (desktop {observed[field]!r})'
        for field in sorted(expected.keys() & observed.keys()):
            yield from report_differences(expected[field], observed[field], f'{path}.{field}')
    elif isinstance(expected, list) and isinstance(observed, list):
        missing = object()
        for i, (left, right) in enumerate(zip_longest(expected, observed, fillvalue=missing), 1):
            row = f'{path}[{i}]'
            if left is missing:
                yield f'{row}: unexpected (desktop {right!r})'
            elif right is missing:
                yield f'{row}: missing (engine {left!r})'
            else:
                yield from report_differences(left, right, row)
    else:
        try:
            compare(expected, observed, path)
        except AssertionError:
            yield f'{path}: engine {expected!r}, desktop {observed!r}'


@pytest.fixture(scope='module')
def current_engine_replay(native_capture_replays):
    case, reply, _, source, arguments, _, _ = native_capture_replays
    expected, direct_table = fit_capture_directly(source, arguments)
    return case, reply, expected, direct_table


def test_chatgpt_capture_matches_current_engine(current_engine_replay):
    case, reply, expected, direct_table = current_engine_replay
    differences = list(report_differences(expected, reply.get('report')))
    table = reply.get('report_table')
    if isinstance(table, str) and table != direct_table:
        differences.extend(
            unified_diff(
                direct_table.splitlines(keepends=True),
                table.splitlines(keepends=True),
                fromfile='current direct engine table',
                tofile='current desktop table',
            )
        )
    elif not isinstance(table, str):
        differences.append(f'Current desktop table is missing or is not text: {table!r}')
    assert not differences, (
        f'{case}: the current desktop report and complete step table must agree with the engine:\n'
        + '\n'.join(differences)
    )


def test_chatgpt_capture_displays_native_table(native_capture_replays):
    case, reply, rendered, *_ = native_capture_replays
    titles = assert_displayed(reply['report'], rendered)
    # Each archived project has a ticked scale. ADR-0171 rule 2 tries the ticked set together,
    # then retries from the start with scales alone before bringing back the ticked set.
    assert list(dict.fromkeys(titles))[:3] == [
        'Step 1: All selected parameters at once',
        'Step 2: Scale',
        'Step 3: All selected parameters at once, second attempt',
    ], f'The native card must distinguish the two attempts and their scale-first step for {case}'
