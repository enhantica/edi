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
