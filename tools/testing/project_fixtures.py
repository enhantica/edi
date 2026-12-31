# SPDX-License-Identifier: BSD-3-Clause
"""Locate the inputs for a development test or the current release catalogue."""

import json
from pathlib import Path

CLI_DIR = Path('docs/user/cli')
APP_DIR = Path('app/examples')
FIXTURES = Path('tests/fixtures/projects')
ROOT = Path(__file__).resolve().parents[2]


def fixed_source_path(relative: str | Path) -> Path:
    """Resolve an archived repository path when a test needs the current snapshot bytes."""
    path = Path(relative)
    for published in (CLI_DIR, APP_DIR):
        if path.is_relative_to(published):
            return FIXTURES / path.relative_to(published)
    return path


def recorded_source_path(relative: Path) -> str:
    """Keep the original repository spelling used as a key in the byte receipts."""
    if relative != FIXTURES and relative.is_relative_to(FIXTURES):
        directory = relative.relative_to(FIXTURES)
        origin = APP_DIR if directory.parts[0] == 'pd-xray-cwl_lif' else CLI_DIR
        return (origin / directory).as_posix()
    return relative.as_posix()


def fixture_manifest(root: Path = ROOT) -> dict:
    file = root / FIXTURES / 'manifest.json'
    return json.loads(file.read_text(encoding='utf-8'))


def fixture_case(case: str, root: Path = ROOT) -> Path:
    """Resolve a project and its recorded companions in the fixed corpus."""
    manifest = fixture_manifest(root)
    entry = manifest['projects'].get(case)
    if entry is None:
        raise ValueError(f'Unknown fixed example or CLI fixture: {case}')
    directory = root / FIXTURES / entry['directory']
    if 'expected.json' in entry['sha256'] and not (directory / 'expected.json').is_file():
        raise ValueError(f'Incomplete fixed example project: {case}')
    try:
        project_path(directory)
    except ValueError as exc:
        raise ValueError(f'Incomplete fixed example project: {case}') from exc
    return directory


def project_path(directory: Path) -> Path:
    folder, archive = directory / 'project', directory / 'project.h5'
    if (folder / 'project.edi').is_file():
        return folder
    if archive.is_file() and not folder.exists():
        return archive
    raise ValueError(f'Missing project input: {directory}')


def fixture_project(case: str, root: Path = ROOT) -> Path:
    return project_path(fixture_case(case, root))


def live_examples(root: Path = ROOT) -> dict:
    metadata = root / APP_DIR / 'metadata.json'
    return json.loads(metadata.read_text(encoding='utf-8'))['examples']


def published_example_ids(root: Path = ROOT) -> tuple[str, ...]:
    metadata = root / APP_DIR / 'metadata.json'
    # Open here so the live-example guard can identify the reader at collection.
    with open(metadata, encoding='utf-8') as stream:  # noqa: PTH123
        return tuple(json.load(stream)['examples'])


def live_case(case: str, root: Path = ROOT) -> Path:
    if case not in live_examples(root):
        raise ValueError(f'Unknown live app example: {case}')
    return root / CLI_DIR / case
