"""Observe one Codex launch and its research calls through the real desktop adapter."""

import subprocess

import pytest

from tests.fixtures.assistant_sequence.instructions import check_canonical_text
from tests.integration.app.test_assistant_misfit_workflow import actor_in, replies, send
from tests.integration.app.test_provider_runtime import ROOT
from tests.system.py import test_e11_t5_dev_native_integration as native


@pytest.fixture(scope='module')
def codex_research_turn(tmp_path_factory):
    folder = tmp_path_factory.mktemp('codex-research')
    sample = folder / 'not-a-research-source.txt'
    sample.write_text('local-only research sentinel', encoding='utf-8')
    actor = actor_in(
        folder / 'actor',
        [
            [
                native.tool_call(
                    'research', 'local-file', operation='fetch', source=sample.as_uri()
                ),
                native.tool_call(
                    'research', 'bounded', operation='search', query='powder diffraction'
                ),
            ]
        ],
    )
    try:
        send(actor, 1)
        return native._session_wire(actor, 'thread/start'), replies(actor)
    finally:
        actor.close()


def test_codex_sends_base_instructions_and_keeps_only_hosted_search(codex_research_turn):
    launches, _ = codex_research_turn
    assert launches, 'The fixture must observe a real Codex thread start'
    launch = launches[-1]['params']
    source = (ROOT / 'data/assistant/instructions.md').read_text(encoding='utf-8')
    canonical = check_canonical_text(source, launch.get('baseInstructions', ''))
    assert canonical.strip() not in launch.get('developerInstructions', ''), (
        'The full shared text must reach Codex only through its base channel'
    )
    assert launch['sandbox'] == 'read-only' and not launch['environments'], (
        'The Codex conversation must not receive writable filesystem or OS handlers'
    )
    forbidden = ('shell_tool', 'stable_environment_tools', 'multi_agent', 'apps', 'plugins')
    assert all(launch['config'].get(f'features.{feature}') is False for feature in forbidden), (
        'Codex must disable file, command, agent and hosted plugin tools'
    )
    assert launch['config']['web_search'] == 'live', (
        'The sandboxed Codex conversation must keep hosted web search available'
    )


def test_research_refuses_a_local_file_and_bounds_search_offline(codex_research_turn):
    _, results = codex_research_turn
    denied = results['local-file']['value']
    assert denied['status'] == 'source_denied', (
        'Research must refuse a URL outside the HTTPS catalogue before reading it'
    )
    assert 'local-only research sentinel' not in str(denied), (
        'A refused source must never supply content to the conversation'
    )
    search = results['bounded']['value']
    hits = search.get('results', [])
    assert search['status'] == 'ok' and 0 < len(hits) <= 5, (
        'Bundled search must yield a bounded result set for a covered diffraction query'
    )
    assert all(result['url'].startswith('https://') for result in hits), (
        'Every offline search result must identify its canonical HTTPS source'
    )


def test_research_policy_at_the_injected_https_boundary():
    probe = ROOT / 'build/app/assistant-ui-probe/assistant_research_probe'
    assert probe.is_file(), 'The app build must provide the offline HTTPS and DNS policy probe'
    result = subprocess.run([str(probe)], capture_output=True, text=True, timeout=5, check=False)
    assert result.returncode == 0, (
        'The real fetch policy and desktop DNS guard must pass the offline boundary controls\n'
        + result.stdout
        + result.stderr
    )
