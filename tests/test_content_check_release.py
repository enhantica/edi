# SPDX-License-Identifier: BSD-3-Clause
"""The content check's release mode: the dev to main pull request lands as one squash commit."""

from __future__ import annotations

import importlib.util
import subprocess
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[1]
LONG_SUBJECT = 'Merge the release fixes into dev and carry every change along with them ' + 'x' * 8


def _content_check():
    path = ROOT / 'tools/public-release/content_check.py'
    spec = importlib.util.spec_from_file_location('content_check', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def _git(repo: Path, *args: str) -> str:
    return subprocess.run(
        ['git', '-C', str(repo), *args], capture_output=True, text=True, check=True
    ).stdout.strip()


@pytest.fixture
def repo(tmp_path, monkeypatch):
    """A repository whose one change has a clean file and a commit subject over 72 characters."""
    for kind in ('AUTHOR', 'COMMITTER'):
        monkeypatch.setenv(f'GIT_{kind}_NAME', 'Dev')
        monkeypatch.setenv(f'GIT_{kind}_EMAIL', 'dev@example.org')
    _git(tmp_path, 'init', '-q', '-b', 'main')
    (tmp_path / 'notes.txt').write_text('first\n', encoding='utf-8')
    _git(tmp_path, 'add', 'notes.txt')
    _git(tmp_path, 'commit', '-q', '-m', 'Start the notes')
    base = _git(tmp_path, 'rev-parse', 'HEAD')
    (tmp_path / 'notes.txt').write_text('first\nsecond\n', encoding='utf-8')
    _git(tmp_path, 'commit', '-q', '-am', LONG_SUBJECT)
    (tmp_path / 'body.txt').write_text('Two notes.\n', encoding='utf-8')
    monkeypatch.chdir(tmp_path)
    assert len(LONG_SUBJECT) > 72
    return base, tmp_path / 'body.txt'


def test_a_pull_request_still_checks_each_commit(repo, capsys):
    base, body = repo
    args = ['--base', base, '--title', 'Add a note', '--body-file', str(body), '--squash']
    assert _content_check().main(args) == 1
    assert 'over 72' in capsys.readouterr().out


def test_the_release_squash_skips_dev_commits(repo, capsys):
    base, body = repo
    args = ['--base', base, '--title', 'Add a note', '--body-file', str(body)]
    assert _content_check().main([*args, '--squash', '--no-commits']) == 0
    assert not capsys.readouterr().out


def test_the_release_squash_still_checks_its_title(repo, capsys):
    base, body = repo
    args = ['--base', base, '--title', LONG_SUBJECT, '--body-file', str(body)]
    assert _content_check().main([*args, '--squash', '--no-commits']) == 1
    out = capsys.readouterr().out
    assert 'squash commit: the first line' in out
    assert 'commit ' + _git(Path.cwd(), 'rev-parse', 'HEAD')[:12] not in out


@pytest.mark.parametrize('extra', [['--no-commits'], ['--no-commits', '--squash']])
def test_skipping_commits_needs_the_squash_message(repo, extra):
    base, body = repo
    args = ['--base', base, *extra]
    if '--squash' in extra:
        args += ['--body-file', str(body)]  # a squash with no title checks no message either
    with pytest.raises(SystemExit) as refused:
        _content_check().main(args)
    assert refused.value.code == 2
