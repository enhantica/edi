"""Capture instruction delivery at the real desktop provider adapters."""

import os

import pytest

from tests.integration.app.test_assistant_misfit_workflow import actor_in, replies, send
from tests.integration.app.test_provider_runtime import ROOT, run_probe
from tests.system.py import test_e11_t5_dev_native_integration as native


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
@pytest.mark.parametrize('provider', ['claude', 'copilot'])
def test_launch_delivers_the_shared_fit_rules_to_the_conversation(tmp_path, provider):
    source = ROOT / 'data/assistant/instructions.md'
    assert source.is_file(), 'The desktop must use the bundled shared assistant instructions'
    expected = source.read_text(encoding='utf-8').strip()
    rows, launches = run_probe(tmp_path, provider)
    (prompt,) = [row for row in rows if row['event'] == 'prompt']
    if provider == 'claude':
        (turn,) = [row for row in launches if prompt['session'] in row['argv']]
        argv = turn['argv']
        assert '--system-prompt-file' in argv and '--append-system-prompt-file' not in argv, (
            'Claude must receive the instructions through its replacement system prompt'
        )
        tools = set(argv[argv.index('--tools') + 1].split(','))
        assert tools == {'Skill', 'WebSearch', 'WebFetch'}, (
            'Claude must expose the skill and read-only web tools without file or command tools'
        )
        delivered = turn['instructions']
    else:
        (turn,) = [
            row
            for row in rows[: rows.index(prompt)]
            if row['event'] == 'copilot-session-open' and row['session'] == prompt['session']
        ]
        delivered = turn['instructions']
    for tool in ('run_fit_sequence', 'research'):
        delivered = delivered.replace(f'mcp__edi__{tool}', tool).replace(f'edi-{tool}', tool)
    rules = [line.strip() for line in expected.splitlines() if 'Lorentzian' in line]
    assert rules and all(rule in delivered for rule in rules), (
        'The conversation must receive the same base profile rules before its first prompt'
    )
    catalogues = [set(row['names']) for row in rows if row['event'] == 'mcp-tools']
    assert catalogues and all({'run_fit_sequence', 'research'} <= names for names in catalogues), (
        'The launched conversation must have both shared tools in its live catalogue'
    )


def test_codex_sends_base_instructions_and_keeps_only_hosted_search(tmp_path):
    actor = actor_in(tmp_path / 'codex', [[]])
    try:
        send(actor, 1)
        launches = native._session_wire(actor, 'thread/start')
        assert launches, 'The fixture must observe a real Codex thread start'
        launch = launches[-1]['params']
        source = (ROOT / 'data/assistant/instructions.md').read_text(encoding='utf-8')
        rules = [line.strip() for line in source.splitlines() if 'Lorentzian' in line]
        assert rules and all(rule in launch.get('baseInstructions', '') for rule in rules), (
            'Codex must receive the shared profile rules through baseInstructions'
        )
        assert all(rule not in launch.get('developerInstructions', '') for rule in rules), (
            'The shared profile rules must enter Codex once through its base channel'
        )
        assert launch['config']['web_search'] == 'live', (
            'The sandboxed Codex conversation must keep hosted web search available'
        )
    finally:
        actor.close()


def test_research_refuses_a_local_file_and_bounds_search_offline(tmp_path):
    sample = tmp_path / 'not-a-research-source.txt'
    sample.write_text('local-only research sentinel', encoding='utf-8')
    actor = actor_in(
        tmp_path / 'research',
        [
            [
                native.tool_call('research', 'local-file', operation='fetch', url=sample.as_uri()),
                native.tool_call(
                    'research', 'bounded', operation='search', query='powder diffraction'
                ),
            ]
        ],
    )
    try:
        send(actor, 1)
        results = replies(actor)
        denied = results['local-file']['value']
        assert denied['status'] == 'source_denied', (
            'Research must refuse a URL outside the HTTPS catalogue before reading it'
        )
        assert 'local-only research sentinel' not in str(denied), (
            'A refused source must never supply content to the conversation'
        )
        search = results['bounded']['value']
        assert search['status'] == 'ok' and 0 < len(search['results']) <= 5, (
            'Bundled search must yield a bounded result set for a covered diffraction query'
        )
        assert all(result['url'].startswith('https://') for result in search['results']), (
            'Every offline search result must identify its canonical HTTPS source'
        )
    finally:
        actor.close()
