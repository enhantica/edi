# SPDX-License-Identifier: BSD-3-Clause
"""Which crysta commits may predate crysta.yml's newest checks: those this change did not pin."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))
from crysta_pin import existing  # noqa: E402 - the script under test

OLD, NEW = 'a' * 40, 'b' * 40


@pytest.fixture
def base(tmp_path, monkeypatch):
    subprocess.run(['git', 'init', '-q', str(tmp_path)], check=True)
    # Single quotes and an indented key: TOML as the SDK reader takes it.
    (tmp_path / 'pixi.toml').write_text(f"[activation.env]\n  CRYSTA_COMMIT = '{OLD}'\n")
    subprocess.run(['git', '-C', str(tmp_path), 'add', 'pixi.toml'], check=True)
    subprocess.run(
        ['git', '-C', str(tmp_path), '-c', 'user.name=t', '-c', 'user.email=t@localhost']
        + ['commit', '-qm', 'base'],
        check=True,
    )
    monkeypatch.chdir(tmp_path)
    return subprocess.check_output(['git', 'rev-parse', 'HEAD'], text=True).strip()


@pytest.mark.usefixtures('base')
def test_a_commit_named_by_hand_is_existing():
    assert existing(NEW, 'workflow_dispatch', NEW, '')


@pytest.mark.usefixtures('base')
def test_the_pinned_commit_of_a_run_by_hand_is_existing():
    assert existing(OLD, 'workflow_dispatch', '', '')


@pytest.mark.parametrize('event', ['push', 'pull_request'])
def test_a_pin_the_base_has_is_existing(base, event):
    assert existing(OLD, event, '', base)


@pytest.mark.parametrize('event', ['push', 'pull_request'])
def test_a_new_pin_is_not(base, event):
    assert not existing(NEW, event, '', base)


@pytest.mark.usefixtures('base')
def test_no_base_to_read_is_not():
    assert not existing(OLD, 'push', '', '')


def test_a_changed_pin_needs_a_qualification_with_the_compile_checks(monkeypatch):
    import crysta_pin  # noqa: PLC0415 - the module under test, patched below

    stored = {'crysta-qualification-linux-' + OLD, 'crysta-portable-checked-Clang-' + OLD}
    monkeypatch.setenv('GITHUB_RUN_ID', '1')
    monkeypatch.setattr(crysta_pin, 'testing', lambda *_: None)
    monkeypatch.setattr(crysta_pin, 'of', lambda *_: (7, 1))
    monkeypatch.setattr(crysta_pin, 'recipe', lambda: 'r')
    monkeypatch.setattr(crysta_pin, 'trusted', lambda *_: ('7', 'p'))
    monkeypatch.setattr(
        crysta_pin, 'artifacts', lambda _repo, name: [name] if name in stored else []
    )
    monkeypatch.setattr(crysta_pin, 'newest', lambda found, _name: found[0] if found else None)
    assert crysta_pin.state('r', OLD, 'linux', again=False) == 'false'
    assert crysta_pin.state('r', OLD, 'linux', again=False, changed=True) == 'true'
    stored.add('crysta-portable-checked-MSVC-' + OLD)
    assert crysta_pin.state('r', OLD, 'linux', again=False, changed=True) == 'false'
