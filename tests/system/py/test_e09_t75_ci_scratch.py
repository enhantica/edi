"""Cancellation at source fetch and SDK download stays inside runner scratch."""

import os
import shutil
import sys
from pathlib import Path

import pytest

from tests.fixtures.e09_t75_archive_take import ROOT, archive_take, take_command
from tests.fixtures.e09_t75_scratch import directories, exercise, observe_tool
from tests.fixtures.native_process import python_program
from tests.integration.py.test_crysta_source_archive import (
    engine,  # noqa: F401
    git,
    source_runner_env,
)


@pytest.mark.parametrize('ending', ['finish', 'fail', 'term', 'kill'])
def test_source_fetch_scratch_is_contained_in_runner_temp(tmp_path, engine, ending):  # noqa: F811
    remote, pin = engine
    host = tmp_path / 'edi'
    scripts = host / 'tools/ci'
    scripts.mkdir(parents=True)
    for name in ('crysta_fetch.py', 'public_log.py', 'source_lists.py', 'portable_paths.py'):
        shutil.copyfile(ROOT / 'tools/ci' / name, scripts / name)
    (host / 'cmake').mkdir()
    (host / 'cmake/EdiGuiBase.cmake').touch()
    git(host, 'init', '-q')
    git(host, 'add', '--', 'tools/ci')
    bin_dir = tmp_path / 'bin'
    bin_dir.mkdir()
    system_git = shutil.which('git')
    proxy = python_program(
        bin_dir / 'git',
        f'import os, sys\nos.execv({system_git!r}, [{system_git!r}, *sys.argv[1:]])',
    )
    env = {
        **source_runner_env(tmp_path / 'source answer', remote.parents[1]),
        'PATH': os.pathsep.join((str(bin_dir), os.environ['PATH'])),
        'TOKEN': 'local-source-fixture',
    }
    _, job = directories(tmp_path, env)
    env['GITHUB_ENV'] = str(job / 'environment')
    observe_tool(proxy, "'fetch' in a")
    exercise([sys.executable, str(scripts / 'crysta_fetch.py'), pin], host, env, ending)


@pytest.mark.parametrize('ending', ['finish', 'fail', 'term', 'kill'])
def test_archive_download_scratch_is_contained_in_runner_temp(tmp_path, ending):
    _, env = archive_take(tmp_path)
    _, job = directories(tmp_path, env)
    destination = job / 'archives'
    destination.mkdir()
    observe_tool(Path(tmp_path / 'bin/gh'), "a[:2] == ['run', 'download']")
    if ending == 'fail':
        (tmp_path / 'mode').write_text('interrupted')
    exercise(take_command(destination), ROOT, env, ending)
