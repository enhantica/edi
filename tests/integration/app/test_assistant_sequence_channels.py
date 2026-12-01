"""Capture instruction delivery at the real desktop provider adapters."""

import os
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.instructions import check_canonical_text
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
        delivered = turn['prompt_files']['--system-prompt-file']
    else:
        (turn,) = [
            row
            for row in rows[: rows.index(prompt)]
            if row['event'] == 'copilot-session-open' and row['session'] == prompt['session']
        ]
        delivered = turn['instructions']
    prefix = 'mcp__edi__' if provider == 'claude' else 'edi-'
    check_canonical_text(expected, delivered, prefix)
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
        canonical = check_canonical_text(source, launch.get('baseInstructions', ''))
        assert canonical.strip() not in launch.get('developerInstructions', ''), (
            'The full shared text must reach Codex only through its base channel'
        )
        assert launch['sandbox'] == 'read-only' and not launch['environments'], (
            'The Codex conversation must not receive writable filesystem or OS handlers'
        )
        forbidden = ('shell_tool', 'stable_environment_tools', 'multi_agent', 'apps', 'plugins')
        assert all(
            launch['config'].get(f'features.{feature}') is False for feature in forbidden
        ), 'Codex must disable file, command, agent and hosted plugin tools'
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


def test_codex_sequence_call_reaches_engine_and_has_one_desktop_undo(tmp_path):
    scope = {'experiments': ['bank']}
    givens = {'subset': ['experiments[bank].background[1].coef']}
    calls = [
        [native.tool_call('run_fit_sequence', 'comparable-sequence', scope=scope, givens=givens)],
        [native.tool_call('undo_fit', 'revert-sequence')],
    ]
    actor = actor_in(tmp_path / 'recorded-codex', calls)
    try:
        witness_path = tmp_path / 'engine-witness'
        shutil.copytree(actor.folder / 'project', witness_path)
        witness = edi.Project.load(witness_path)
        expected = witness.fit_sequence(scope=scope, givens=givens)
        assert expected['status'] == 'completed' and expected['parameters'], (
            'The direct reference call must reach an accepted engine fit on the identical project'
        )
        assert expected['n_points'] == 9, (
            'The bank-only replay input must exclude all nine observations in the other bank'
        )
        before = actor.command('pattern_inputs')['reply']['patterns']
        send(actor, 1)
        result = replies(actor)['comparable-sequence']
        assert result['success'], 'The recorded call must reach the native sequence dispatcher'
        report = result['value']['report']
        assert (
            report['n_points'] == expected['n_points'] and report['n_free'] == expected['n_free']
        ), 'The adapter must retain the engine observation and parameter populations'
        assert report['reduced_chi_square'] == pytest.approx(
            expected['reduced_chi_square'], rel=1e-8, abs=1e-10
        ), 'The live adapter must return the actual engine result for the specified scope'
        assert report['parameters'] == expected['parameters'], (
            'The result must carry the independently repeated fitted directions and values'
        )
        after = actor.command('pattern_inputs')['reply']['patterns']
        assert after != before, 'The accepted sequence must change the live project'
        send(actor, 2)
        assert replies(actor)['revert-sequence']['success'], (
            'One ordinary desktop Undo must be available after the sequence'
        )
        assert actor.command('pattern_inputs')['reply']['patterns'] == before, (
            'One Undo must restore all pre-sequence patterns'
        )
    finally:
        actor.close()


@pytest.fixture(scope='module')
def copilot_default_observations(tmp_path_factory):
    observations = {}
    for scenario in ('copilot-listed-default', ''):
        folder = tmp_path_factory.mktemp('copilot-default')
        rows, _ = run_probe(folder, 'copilot', scenario=scenario)
        (settings,) = [row for row in rows if row['event'] == 'copilot-prompt-settings']
        observations[scenario] = settings
    return observations


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
@pytest.mark.parametrize(
    ('scenario', 'expected'), [('copilot-listed-default', 'gpt-6.2-sol'), ('', 'gpt-4.1')]
)
def test_fresh_copilot_composer_applies_only_an_offered_default(
    copilot_default_observations, scenario, expected
):
    settings = copilot_default_observations[scenario]
    assert settings['model'] == expected, (
        'A new conversation must use the configured default only when its account offers it'
    )
    if scenario:
        assert settings['effort'] == 'medium', 'The selected default must use medium effort'
