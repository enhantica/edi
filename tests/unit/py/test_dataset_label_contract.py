"""Owner-approved experiment, structure, workflow and lesson labels."""

import json
from pathlib import Path

import pytest

pytestmark = pytest.mark.live_examples(
    'The released example tags must use the declared data labels.'
)

ROOT = Path(__file__).resolve().parents[3]


def test_label_vocabulary():
    groups = json.loads((ROOT / 'app/examples/tags.json').read_text())['tags']
    labels = {item['label'] for group in groups.values() for item in group.values()}
    expected = {
        'pd',
        'sc',
        'neut',
        'xray',
        'cwl',
        'tof',
        'Bragg',
        'total',
        'atom',
        'mode',
        'crystal',
        'magnetic',
        'Rietveld',
        'Le Bail',
        'Pawley',
        'fitting',
        'simulation',
        'single',
        'joint',
        'sequential',
        'independent',
        'AI',
        'App',
        'Python',
        'Command line',
        'Beginner',
        'Intermediate',
        'Advanced',
        'All types',
    }
    assert expected <= labels, f'Every approved label is available: missing {expected - labels}'
    retired = {
        'Fitting',
        'Simulation',
        'Single dataset',
        'Joint',
        'Sequential',
        'Independent',
        'Crystal structure',
        'Magnetic structure',
        'Atom-based',
        'Mode-based',
        'AI assistant',
    }
    retired_entries = {
        (family, token, item['label'])
        for family, group in groups.items()
        for token, item in group.items()
        if item['label'] in retired
    }
    assert retired_entries == {('topic', 'AI assistant', 'AI assistant')}, (
        'Only the authored AI assistant lesson topic uses a spelling retired for example chips: '
        f'{retired_entries}'
    )
    assert groups['interface']['assistant']['label'] == 'AI', (
        'The assistant interface chip retains its short approved spelling'
    )


def test_label_icons_use_the_pinned_motif():
    groups = json.loads((ROOT / 'app/examples/tags.json').read_text())['tags']
    icons = json.loads((ROOT / 'website/icons.json').read_text())
    by_label = {item['label']: item for group in groups.values() for item in group.values()}
    expected = {
        'fitting': 'minimizer',
        'simulation': 'pattern',
        'crystal': 'structure',
        'AI': 'assistant',
    }
    adapted = {'single', 'joint', 'sequential', 'independent', 'magnetic'}
    used = {}
    for label in sorted(expected.keys() | adapted):
        icon = by_label.get(label, {}).get('icon', '')
        assert icon.startswith('ed:'), f'The {label} label selects a motif glyph by name'
        name = icon.removeprefix('ed:')
        assert name in icons, f'The synced motif asset contains the {label} glyph'
        if label in expected:
            assert name == expected[label], f'The {label} label uses its approved existing drawing'
        glyph = by_label[label].get('glyph')
        assert not glyph or glyph == chr(icons[name]['codepoint']), (
            f'The {label} label carries only the motif codepoint'
        )
        used[label] = name
    assert len(set(used.values())) == len(used), 'Each icon-bearing label uses its own drawing'


def test_motif_pin_includes_new_label_assets():
    pin = json.loads((ROOT / 'tools/motif/pin.json').read_text())
    previous = 'd9550447401408118bd00c90982eb8546480651d'
    assert pin['commit'] != previous, 'The label work advances the product motif pin'
    paths = pin['files']
    assert {f'dist/ed-{family}.ttf' for family in ('light', 'solid', 'tech')} <= paths.keys(), (
        'The pin includes all three motif font families'
    )
