# SPDX-License-Identifier: BSD-3-Clause
"""Read the desktop's log of the updates GitHub Copilot sends during a turn."""

import os

import pytest

from tests.integration.app.test_provider_runtime import require_selected_file_reply, run_probe


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
def test_copilot_logs_a_call_without_a_tool_name_once_and_goes_on(tmp_path):
    rows, _ = run_probe(tmp_path, 'copilot', scenario='copilot-unnamed-tool')
    require_selected_file_reply(rows)
    log = (tmp_path / 'desktop.log').read_text(encoding='utf-8')
    # The peer sends one call with an id, an empty title and the kind `other`: first running, then
    # completed. The fields are the keys of the first of the two updates, in alphabetical order.
    assert log.count('copilot: a tool call names no tool;') == 1, (
        'A call that never names its tool must be logged once, not at each of its updates'
    )
    assert (
        'copilot: a tool call names no tool; status in_progress kind other '
        'fields kind,sessionUpdate,status,title,toolCallId input'
    ) in log, 'The log must describe the update that started the call'
    assert log.count('copilot: tool call nnamed01 kind other title') == 1, (
        'The first update of a call must be logged once, under the end of its id'
    )
    assert log.count('copilot: Info: Disabled tools: bash, glob, view') == 1, (
        "The runtime's own notice must go to the log"
    )
