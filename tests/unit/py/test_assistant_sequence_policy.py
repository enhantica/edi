"""Check the bundled assistant instruction and provider policy sources."""

import json
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
ASSISTANT = ROOT / 'data/assistant'


def test_shared_instructions_include_the_profile_rules_and_research_entry_point():
    path = ASSISTANT / 'instructions.md'
    assert path.is_file(), 'The app must ship one instruction source shared by every provider'
    instructions = path.read_text(encoding='utf-8')
    assert all(term in instructions for term in ('run_fit_sequence', 'research', ' X ', ' Y ')), (
        'The base instructions must name the standard fit, research and both profile terms'
    )
    text = instructions.lower()
    assert all(term in text for term in ('lorentzian', 'negative', 'width', 'measured range')), (
        'The base profile rules must address negative starts and widths over the measured range'
    )


def test_shared_instructions_keep_small_bank_offsets_free():
    text = (ASSISTANT / 'instructions.md').read_text(encoding='utf-8')
    rules = next(line for line in text.splitlines() if line.startswith('Peak-profile rules'))
    exception = next(
        (sentence for sentence in rules.split('. ') if 'offset is the exception' in sentence), ''
    )
    assert 'time offset of a bank' in exception and 'stays fitted when it is small' in exception, (
        'The shared instructions exempt bank offsets from the two-s.u. profile rule'
    )
    assert all(
        condition in exception
        for condition in ('user fixed it', 'above 0.99', 'has no s.u.', 'does not converge')
    ), 'The shared instructions give the conditions that can hold an instrument offset'


def test_shared_instructions_pass_even_unchecked_user_holds_to_auto_fit():
    text = (ASSISTANT / 'instructions.md').read_text(encoding='utf-8')
    assert (
        'givens.fixed every parameter the user asks to hold, whether its Free box is ticked or not'
        in text
    ), 'An unchecked parameter the user wants held must still reach Auto fit in givens.fixed'


def test_chat_table_renders_a_kept_offsets_reason_with_the_fit_results_formatter():
    view = (ROOT / 'app/src/fit_view_model.cpp').read_text(encoding='utf-8')
    clicks, tables = view.split('FitViewModel::stagedClicks(', 1)[1].split(
        'FitViewModel::stagedTables(', 1
    )
    assert 'kept && edi::zero_offset_path(path)' in clicks and (
        'words_of(items).held(path, why ? outcome.reason : std::string())' in clicks
    ), 'The chat app passes a kept offset and its own stage reason to the shared formatter'
    assert 'ended = tr("%1, held: %2").arg(ended, held.join(' in clicks and (
        'stagedChange(outcome), ended,' in clicks
    ), 'The formatted hold belongs to the stage outcome returned to the chat table'
    assert 'stagedClicks(number, outcome, items)' in tables and 'click.ended' in tables, (
        'The chat table prints the stage outcome that carries the offset and its reason'
    )


@pytest.mark.parametrize(
    ('provider', 'model'), [('chatgpt', 'gpt-6-luna'), ('copilot', 'gpt-6.2-sol')]
)
def test_provider_defaults_are_explicit_and_keep_medium_effort(provider, model):
    path = ASSISTANT / 'model-defaults.json'
    assert path.is_file(), 'The composer must ship a per-provider default model policy'
    policy = json.loads(path.read_text(encoding='utf-8'))
    choices = {row['provider']: row for row in policy['providers']}
    assert choices[provider]['model'] == model and choices[provider]['effort'] == 'medium', (
        'The initial provider choice must use the tested model and effort when listed'
    )
