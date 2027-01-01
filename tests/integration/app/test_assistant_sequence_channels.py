"""Capture instruction delivery at the real desktop provider adapters."""

import os
import shutil

import edi
import pytest

from tests.fixtures.assistant_sequence.instructions import check_canonical_text
from tests.fixtures.example_text import replaced
from tests.integration.app.test_assistant_misfit_workflow import actor_in, replies, send
from tests.integration.app.test_provider_runtime import ROOT, run_probe
from tests.system.py import test_e11_t5_dev_native_integration as native


@pytest.mark.skipif(os.name == 'nt', reason='The offline CLI fixture is a shell script')
@pytest.mark.parametrize('provider', ['claude', 'copilot'])
def test_launch_delivers_the_shared_fit_rules_to_the_conversation(tmp_path, provider):
    source = ROOT / 'data/assistant/instructions.md'
    assert source.is_file(), 'The desktop must use the bundled shared assistant instructions'
    expected = source.read_text(encoding='utf-8')
    rows, launches = run_probe(tmp_path, provider)
    (prompt,) = [row for row in rows if row['event'] == 'prompt']
    if provider == 'claude':
        (turn,) = [row for row in launches if prompt['session'] in row['argv']]
        argv = turn['argv']
        assert '--system-prompt-file' in argv and '--append-system-prompt-file' not in argv, (
            'Claude must receive the instructions through its replacement system prompt'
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
    catalogues = [set(row['names']) for row in rows if row['event'] == 'mcp-tools']
    assert catalogues, 'The fixture must observe the tool catalogue of the live conversation'
    skills = tuple(
        path.read_text(encoding='utf-8')
        for path in sorted((ROOT / 'data/assistant/skills').glob('*/SKILL.md'))
    )
    check_canonical_text(
        expected, delivered, prefix, tool_names=catalogues[0], skill_bodies=skills
    )
    if provider == 'claude':
        tools = set(argv[argv.index('--tools') + 1].split(','))
        assert tools == {'Skill', 'WebSearch', 'WebFetch'}, (
            'Claude must expose the skill and read-only web tools without file or command tools'
        )
    assert all({'run_fit_sequence', 'research'} <= names for names in catalogues), (
        'The launched conversation must have both shared tools in its live catalogue'
    )


def desktop_fit_state(actor):
    actor.until(lambda row: not row['ui']['project']['calculating'])
    receipt = actor.command('pattern_inputs')
    project = receipt['ui']['project']
    return {
        'parameters': {
            row['path']: (row['value'], row['free'], row['dependence'])
            for row in project['parameters']
        },
        'aliases': project['aliases'],
        'constraints': project['constraints'],
        'patterns': receipt['reply']['patterns'],
        'can_undo': project['can_undo'],
    }


@pytest.mark.parametrize(
    'mixed_site', [False, True], ids=['scoped-bank', 'new-mixed-site-relation']
)
def test_codex_sequence_call_reaches_engine_and_has_one_desktop_undo(tmp_path, mixed_site):
    def prepare(root):
        if mixed_site:
            shutil.rmtree(root)
            shutil.copytree(ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project', root)
            analysis = root / 'analysis/analysis.edi'
            analysis.write_text(
                analysis.read_text(encoding='utf-8').split('loop_', 1)[0], encoding='utf-8'
            )
        else:
            bank = root / 'experiments/bank.edi'
            bank.write_text(
                replaced(bank.read_text(encoding='utf-8'), '1 0 4()\n', '1 0 4\n'),
                encoding='utf-8',
            )

    scope = {} if mixed_site else {'experiments': ['bank']}
    path = (
        'structure.atom_sites[La].adp_iso'
        if mixed_site
        else 'experiments[bank].background[1].coef'
    )
    givens = {'subset': [path]}
    call = native.tool_call('run_fit_sequence', 'comparable-sequence', scope=scope, givens=givens)
    actor = actor_in(tmp_path / 'recorded-codex', [[call]], prepare=prepare)
    try:
        witness_path = tmp_path / 'engine-witness'
        shutil.copytree(actor.folder / 'project', witness_path)
        witness = edi.Project.load(witness_path)
        expected = witness.fit_sequence(scope=scope, givens=givens)
        assert expected['status'] == 'completed' and expected['parameters'], (
            'The direct reference call must reach an accepted engine fit on the identical project'
        )
        if mixed_site:
            assert expected['relations_added'], 'The native witness must create the missing tie'
        before = desktop_fit_state(actor)
        assert not before['can_undo'], (
            'The freshly opened sequence fixture must have no Undo entry'
        )
        send(actor, 1)
        received = replies(actor)
        assert list(received) == ['comparable-sequence'], (
            'The desktop adapter must return exactly the single dispatched fit call'
        )
        result = received['comparable-sequence']
        assert result['success'], 'The recorded call must reach the native sequence dispatcher'
        report = result['value']['report']
        if not mixed_site:
            assert report['n_points'] == expected['n_points'] == 9, (
                'Both engine entry points must scope the fit to nine points from the selected bank'
            )
        assert (
            report['n_points'] == expected['n_points'] and report['n_free'] == expected['n_free']
        ), 'The adapter must retain the engine observation and parameter populations'
        assert report['reduced_chi_square'] == pytest.approx(
            expected['reduced_chi_square'], rel=1e-8, abs=1e-10
        ), 'The live adapter must return the actual engine result for the specified scope'
        assert report['parameters'] == expected['parameters'], (
            'The result must carry the independently repeated fitted directions and values'
        )
        after = desktop_fit_state(actor)
        assert after['can_undo'] and after['patterns'] != before['patterns'], (
            'The accepted sequence must change plotted patterns and add an ordinary Undo entry'
        )
        assert any(
            before['parameters'][key][0] != value[0] for key, value in after['parameters'].items()
        ), 'The live sequence must exercise actual parameter value restoration'
        assert any(
            before['parameters'][key][1] != value[1] for key, value in after['parameters'].items()
        ), 'The initially held directions must exercise actual free-flag restoration'
        if mixed_site:
            assert after['aliases'] != before['aliases'] and after['constraints'], (
                'The accepted mixed-site sequence must create a live alias and constraint'
            )
        actor.command('undo')
        assert desktop_fit_state(actor) == before, (
            'One desktop Undo must restore values, flags, relations, patterns and stack state'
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
