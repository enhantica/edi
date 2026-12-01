"""Check that the offline Claude observer captures the actual prompt file."""

import json
import sys

import pytest

from tests.fixtures.assistant_providers import wire_peer


@pytest.mark.parametrize('flag', ['--system-prompt-file', '--append-system-prompt-file'])
def test_claude_peer_retains_prompt_bytes_and_delivering_flag(tmp_path, monkeypatch, flag):
    home = tmp_path / 'account'
    home.mkdir()
    (home / 'fixture-account.txt').write_text('fixture@example.invalid', encoding='utf-8')
    prompt = tmp_path / 'current.md'
    body = 'Fixture instruction.\n\nRetain spacing and the final newline.\n'
    prompt.write_text(body, encoding='utf-8')
    receipt = tmp_path / 'launch.jsonl'
    monkeypatch.setenv('CLAUDE_CONFIG_DIR', str(home))
    monkeypatch.setenv('EDI_PROVIDER_TEST_RECEIPT', str(receipt))
    monkeypatch.setattr(sys, 'argv', ['wire-peer', 'claude', 'auth', 'status', flag, str(prompt)])
    wire_peer.main()
    rows = [json.loads(line) for line in receipt.read_text(encoding='utf-8').splitlines()]
    (launch,) = [row for row in rows if row['event'] == 'launch']
    assert launch['prompt_files'] == {flag: body}, (
        'The observer must retain exact prompt bytes and distinguish replacement from append'
    )
