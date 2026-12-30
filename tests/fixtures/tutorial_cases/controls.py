"""Disposable metadata-only completeness controls; these authored placeholders are never fitted."""

import json
from pathlib import Path

from tests.fixtures.tutorial_cases.contract import CASES, ROOT


def overlay(source, destination):
    destination.mkdir()
    for path in source.iterdir():
        Path(destination / path.name).symlink_to(path.resolve(), target_is_directory=path.is_dir())
    return destination


def writable(root, relative):
    path = Path(relative)
    current = root
    for part in path.parts[:-1]:
        current /= part
        if current.is_symlink():
            source = current.resolve()
            current.unlink()
            overlay(source, current)
        else:
            current.mkdir(exist_ok=True)
    result = root / path
    if result.is_symlink():
        original = result.read_bytes()
        result.unlink()
        result.write_bytes(original)
    return result


def write_json(root, relative, document):
    writable(root, relative).write_text(json.dumps(document, indent=2) + '\n')


def complete_metadata_tree(destination):
    root = overlay(ROOT, destination)
    manifest = json.loads((ROOT / 'app/tutorials/manifest.json').read_text())
    # The per-case app artefacts are still pending. Provide them only for the two removal controls.
    for case in (CASES[0], CASES[-1]):
        path = f'website/surfaces/docs/application/tutorials/cases/{case}.md'
        if not (root / path).is_file():
            writable(root, path).write_text('# Authored app tutorial control\n')
        if case not in {entry['id'] for entry in manifest['tutorials']}:
            manifest['tutorials'].append({
                'id': case,
                'steps': [{'title': 'Authored control', 'target': 'home.start'}],
            })
    write_json(root, 'app/tutorials/manifest.json', manifest)
    return root
