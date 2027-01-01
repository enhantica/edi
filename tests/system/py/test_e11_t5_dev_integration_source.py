"""Source deliverables only; these gates make no native/runtime/science claim.

Baseline hashes come from frozen dev, not the assistant implementation. Real Main
actors and native OFF/ON observations separately qualify integrated behavior.
"""

from __future__ import annotations

import hashlib
import json
import re
import tomllib
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
BASELINE = json.loads(
    (ROOT / 'tests/fixtures/assistant_dev_integration/baseline.json').read_text()
)


UPDATES = json.loads(
    (ROOT / 'tests/fixtures/assistant_dev_integration/source_updates.json').read_text()
)


def current_identity(name, previous):
    if name not in UPDATES:
        return previous
    update = UPDATES[name]
    assert update['before'] == previous, (
        'An identity adaptation must retain its exact original source pin'
    )
    return update['after']


def test_port_retains_current_gui_and_sdk_identities():
    gui = (ROOT / 'cmake/EdiGuiBase.cmake').read_text()
    pins = re.findall(r'(?m)^set\(EDI_GUI_COMPONENTS_SHA\s+([0-9a-f]{40})\)', gui)
    assert pins == [current_identity('gui_commit', BASELINE['gui_commit'])], (
        'Assistant integration retains the current GUI pin'
    )
    config = tomllib.loads((ROOT / 'pixi.toml').read_text())
    expected = current_identity('sdk_tag', BASELINE['sdk_tag']).removeprefix('build-')
    assert config['activation']['env']['CRYSTA_COMMIT'] == expected, (
        'ADR-0083 selects the current crysta SDK through one shared source commit'
    )
    sdk_keys = {'CRYSTA_COMMIT', 'CRYSTA_SDK_TAG'}
    assert all(
        sdk_keys.isdisjoint(target.get('activation', {}).get('env', {}))
        for target in config['target'].values()
    ), 'Every platform must select its SDK through the shared source commit'


@pytest.mark.parametrize(
    ('relative', 'expected'),
    [row for row in BASELINE['preserved_files'].items() if row[0].startswith('docs/')],
)
def test_port_preserves_current_estimator_and_existing_adr_identities(relative, expected):
    expected = current_identity(relative, expected)
    path = ROOT / relative
    assert path.is_file(), f'Current dev source is retained: {relative}'
    assert hashlib.sha256(path.read_bytes()).hexdigest() == expected, (
        f'{relative} must match its declared source regression pin; '
        'assistant ADRs need distinct identities'
    )


ESTIMATE = re.compile(r'(?<!\w)(?:\w+::)?estimate_background(?:_points|_series)?\(')


def test_the_assistant_estimates_a_background_as_the_app_does():
    """There is one estimate, which the assistant asks the app for (ADR-0040).

    Before: the header of the estimate was compared byte by byte, so each new function in it was
    a failure. After: who computes an estimate, and how the assistant reaches it.
    """
    sources = {
        path.relative_to(ROOT).as_posix(): path.read_text(encoding='utf-8')
        for folder in ('app/src', 'assistant', 'cli', 'core/src', 'lib/src')
        for path in sorted((ROOT / folder).rglob('*.[ch]pp'))
    }
    of_assistant = {name: text for name, text in sources.items() if 'assistant' in name}
    assert 'app/src/assistant_view_model.cpp' in of_assistant, 'The sources of the assistant'
    engine = {name for name, text in sources.items() if 'crysta::estimate_background' in text}
    assert engine == {'core/src/adapter.cpp'}, f'One place asks the engine: {engine}'
    own = {name for name, text in of_assistant.items() if ESTIMATE.search(text)}
    assert not own, f'The assistant computes no estimate of its own: {own}'
    assert '->estimateBackgroundFor(' in sources['app/src/assistant_view_model.cpp'], (
        "The assistant runs the app's Estimate"
    )
    app = sources['app/src/project_view_model.cpp']
    start = app.index('ProjectViewModel::estimateBackgroundFor(const edi::ExperimentBase*')
    body = app[start : app.index('\n}\n', start)]
    assert 'edi::estimate_background(' in body, "The app's Estimate uses the one estimate"


def test_port_does_not_restore_retired_local_gui_components():
    base = ROOT / 'app/qml/Base/Gui/Components'
    assert not (base / 'TableViewParameter.qml').exists(), (
        'ADR-0029 uses ListViewParameter rather than a retired local TableViewParameter'
    )
    cmake = (ROOT / 'cmake/EdiGuiBase.cmake').read_text()
    seams = [line.split()[1:] for line in cmake.splitlines() if 'REPLACED ContentPage' in line]
    assert len(seams) == 1, 'ADR-0015 declares the Components replacement seams in the base module'
    for name in ('ListView', 'ListViewParameter'):
        assert (base / f'{name}.qml').is_file() and any(
            token.rstrip(')') == name for token in seams[0]
        ), f'{name} must be a declared and shipped base replacement'


def test_shipped_skills_have_exact_self_contained_content_identity():
    folder = ROOT / 'data/assistant/skills'
    index = folder / 'index.json'
    assert index.is_file(), 'The integrated assistant must ship its actual versioned skills'
    manifest = json.loads(index.read_text())
    assert manifest['schema'] == 'edi.assistant.skills/1', (
        'Required: shipped skills have exact self contained content identity.'
    )
    rows = manifest['skills']
    assert rows, 'The shipped skill manifest cannot be an empty availability claim'
    names = [row['id'] for row in rows]
    assert len(names) == len(set(names)), 'Every shipped skill has one unambiguous identity'
    resolved_paths = []
    for row in rows:
        assert re.fullmatch(r'\d+\.\d+\.\d+', row['version']), (
            'A reportable shipped skill version must be explicit'
        )
        path = (folder / row['path']).resolve()
        assert path.is_relative_to(folder.resolve()) and path.name == 'SKILL.md', (
            'Skill registration cannot escape its shipped resource root'
        )
        assert path.is_file(), f'Skill {row["id"]} must resolve to actual packaged content'
        content = path.read_bytes()
        assert hashlib.sha256(content).hexdigest() == row['sha256'], (
            f'Skill {row["id"]} must disclose the identity of its actual current content'
        )
        assert content.strip(), 'An empty resource is not usable skill guidance'
        resolved_paths.append(path)
    assert len(resolved_paths) == len(set(resolved_paths)), (
        'Distinct skill identities cannot silently alias the same resource'
    )
