# SPDX-License-Identifier: BSD-3-Clause
"""Offline controls for native static-analysis inputs."""

import subprocess
import sys
from pathlib import Path

import pytest

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / 'tools' / 'ci'))
import moc_artifact
import static_scope


def git(*args):
    return subprocess.check_output(['git', *args], text=True).strip()


@pytest.fixture
def checkout(tmp_path, monkeypatch):
    monkeypatch.chdir(tmp_path)
    git('init', '-q')
    git('config', 'user.name', 'Fixture')
    git('config', 'user.email', 'fixture@example.com')
    return tmp_path


def commit(*names):
    git('add', '--', *names)
    git('commit', '-qm', 'Fixture')
    return git('rev-parse', 'HEAD')


def test_reverse_includes(checkout):
    sources = {
        'app/value.h': '#pragma once\n',
        'app/model.h': '#include /* value */ "value.h"\n',
        'app/model.cpp': '#include \\\n "model.h"\n',
        'app/other.cpp': '// #include "value.h"\n',
    }
    (checkout / 'app').mkdir()
    for name, content in sources.items():
        Path(name).write_text(content, encoding='utf-8')
    base = commit(*sources)
    Path('app/value.h').write_text('#pragma once\nint value();\n', encoding='utf-8')
    commit('app/value.h')
    assert static_scope.affected(base)[0] == {'app/value.h', 'app/model.h', 'app/model.cpp'}
    assert static_scope.selected(checkout, [str(checkout / n) for n in sources], base) == [
        str(checkout / n) for n in ('app/value.h', 'app/model.h', 'app/model.cpp')
    ]
    assert static_scope.affected('absent')[0] is None
    assert static_scope.affected('')[0] is None

    Path('app/other.cpp').write_text('#include INCLUDE_MACRO\n', encoding='utf-8')
    commit('app/other.cpp')
    assert static_scope.affected(base)[0] is None
    assert static_scope.affected(git('rev-parse', 'HEAD'))[0] == set()


@pytest.mark.usefixtures('checkout')
def test_added_or_shared_inputs_keep_full_scope():
    Path('README.md').touch()
    base = commit('README.md')
    Path('app').mkdir()
    Path('app/added.cpp').touch()
    commit('app/added.cpp')
    assert static_scope.affected(base)[0] is None
    base = git('rev-parse', 'HEAD')
    Path('README.md').write_text('changed', encoding='utf-8')
    commit('README.md')
    assert static_scope.affected(base)[0] is None


def test_moc_handoff_rejects_configuration_and_byte_drift(checkout, monkeypatch):
    Path('README.md').touch()
    commit('README.md')
    monkeypatch.setenv('GITHUB_RUN_ID', '42')
    monkeypatch.setenv('APP_PLATFORM', 'Linux')
    monkeypatch.setenv('CRYSTA_SOURCE_SHA', 'a' * 40)
    producer, consumer, bundle = (checkout / name for name in ('producer', 'consumer', 'bundle'))
    for tree in (producer, consumer):
        cfg = tree / 'app/CMakeFiles/app_autogen.dir/AutogenInfo.json'
        cfg.parent.mkdir(parents=True)
        cfg.write_text('fixture', encoding='utf-8')
        (tree / 'compile_commands.json').write_text('[]', encoding='utf-8')
    name = 'app/app_autogen/include/source.moc'
    generated = producer / name
    generated.parent.mkdir(parents=True)
    generated.write_text('generated', encoding='utf-8')
    moc_artifact.pack(producer, bundle)
    moc_artifact.restore(consumer, bundle)
    assert (consumer / name).read_bytes() == generated.read_bytes()

    monkeypatch.setenv('GITHUB_RUN_ID', '43')
    with pytest.raises(ValueError, match='configurations differ'):
        moc_artifact.restore(consumer, bundle)
    monkeypatch.setenv('GITHUB_RUN_ID', '42')
    (bundle / 'files' / name).write_text('tampered', encoding='utf-8')
    with pytest.raises(ValueError, match='invalid file'):
        moc_artifact.restore(consumer, bundle)
