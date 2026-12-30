# SPDX-License-Identifier: BSD-3-Clause
"""The fixed cases remain usable when the release examples change."""

import hashlib
import json
import shutil

import pytest

from tools.checks import cli_projects
from tools.testing.project_fixtures import (
    APP_DIR,
    CLI_DIR,
    ROOT,
    fixture_manifest,
    fixture_project,
    live_case,
)

CASE = 'pd-neut-cwl_lbco-hrpt'
LIVE_ROOTS = (CLI_DIR.as_posix(), APP_DIR.as_posix())


def _check_release_references():
    allowance = ROOT / 'tests/fixtures/projects/release-checks.json'
    approved = json.loads(allowance.read_text(encoding='utf-8'))
    references = {}
    inventories = {'tests': ('test*.py', 'tst*.qml', '*test*.cpp'), 'app/tests': ('*.cpp',)}
    for folder, patterns in inventories.items():
        for path in (path for pattern in patterns for path in (ROOT / folder).rglob(pattern)):
            rows = [
                row.strip()
                for row in path.read_text(encoding='utf-8').splitlines()
                if any(root in row for root in LIVE_ROOTS)
            ]
            if rows:
                references[path.relative_to(ROOT).as_posix()] = hashlib.sha256(
                    '\n'.join(rows).encode()
                ).hexdigest()
    stale = {name for name, row in approved.items() if not row['reason'].strip()}
    stale |= references.keys() ^ approved.keys()
    stale |= {
        name
        for name in references.keys() & approved.keys()
        if references[name] != approved[name]['references']
    }
    assert not stale, (
        f'Example regressions use fixed inputs. Undeclared live references: {sorted(stale)}'
    )


def test_fixed_snapshot_matches_its_manifest():
    _check_release_references()
    projects = fixture_manifest()['projects']
    for case, entry in projects.items():
        directory = fixture_project(case).parent
        actual = {
            file.relative_to(directory).as_posix(): hashlib.sha256(file.read_bytes()).hexdigest()
            for file in directory.rglob('*')
            if file.is_file()
        }
        assert actual == entry['sha256'], f'The fixed fixture retains every declared byte: {case}'


def test_live_edit_does_not_change_the_fixed_input(tmp_path, monkeypatch):
    for source in (
        ROOT / 'app/examples/metadata.json',
        ROOT / 'tests/fixtures/projects/manifest.json',
        ROOT / 'docs/user/cli/projects.yml',
    ):
        target = tmp_path / source.relative_to(ROOT)
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(source, target)
    live = live_case(CASE)
    fixed = fixture_project(CASE)
    shutil.copytree(live, tmp_path / live.relative_to(ROOT))
    shutil.copytree(fixed.parent, tmp_path / fixed.parent.relative_to(ROOT))
    payload = (fixed / 'project.edi').read_bytes()

    edited = live_case(CASE, tmp_path) / 'project/project.edi'
    original = b'_metadata.name pd-neut-cwl_lbco-hrpt'
    replacement = b'_metadata.name changed-live-example'
    assert original in payload, 'The fixture has the authored project name'
    edited.write_bytes(payload.replace(original, replacement, 1))
    assert replacement in edited.read_bytes(), 'The release path reads the changed app input'
    fixed = fixture_project(CASE, tmp_path) / 'project.edi'
    assert fixed.read_bytes() == payload, 'A release edit leaves the fixed regression input intact'
    (tmp_path / 'docs/user/cli/projects.yml').unlink()
    seen = []
    monkeypatch.setattr(
        cli_projects, 'run_project', lambda _root, case, *, fixed: seen.append((case, fixed)) or []
    )
    arguments = ['--root', str(tmp_path), '--project', CASE]
    assert cli_projects.main([*arguments, '--fixed']) == 0 and seen == [(CASE, True)], (
        'The development CLI selects its case even after the live registry is removed'
    )
    assert cli_projects.main(arguments) == 1, 'The release CLI requires its own live registry'
    fixed.unlink()
    with pytest.raises(ValueError, match='Incomplete fixed example project'):
        fixture_project(CASE, tmp_path)


def test_cli_archive_and_unregistered_case_are_distinct():
    archive = fixture_project('pd-neut-cwl_lbco-hrpt_h5')
    assert archive.name == 'project.h5', 'The CLI-only NeXus case keeps its original archive'
    with pytest.raises(ValueError, match='Unknown fixed example or CLI fixture'):
        fixture_project('unknown-case')
