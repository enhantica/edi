# SPDX-License-Identifier: BSD-3-Clause
"""A test that leaves a second name on a file of the repository fails; its helper leaves none."""

import os
import shutil
import subprocess

import pytest

from tools.testing import second_names


@pytest.fixture
def checkout(tmp_path, monkeypatch):
    """A small repository with one file Git keeps and one it does not."""
    root = (tmp_path / 'checkout').resolve()
    root.mkdir()
    for name in ('kept.py', 'built.o'):
        (root / name).write_text(name)
    for command in (['init', '-q'], ['add', 'kept.py']):
        subprocess.run(['git', *command], cwd=root, check=True)
    monkeypatch.setattr(second_names, 'ROOT', root)
    return root


@pytest.fixture
def guard():
    guard = second_names.SecondNames()
    guard.pytest_sessionstart()
    yield guard
    guard.pytest_sessionfinish()


def end_of_a_test(guard):
    """Run the guard around an ended test, as pytest does."""
    around = guard.pytest_runtest_teardown()
    next(around)
    with pytest.raises(StopIteration):
        around.send(None)


def test_a_second_name_left_on_a_kept_file_fails_the_test(checkout, guard, tmp_path):
    shutil.copytree(checkout, tmp_path / 'copy', copy_function=os.link)
    with pytest.raises(pytest.fail.Exception, match=r'leaves 1 second names .*: kept\.py is also'):
        end_of_a_test(guard)
    end_of_a_test(guard)
    (tmp_path / 'second').hardlink_to(checkout / 'kept.py')
    assert guard.left() == [f'kept.py is also {tmp_path.resolve() / "second"}'], (
        'The guard sees a name made by pathlib too'
    )


def test_a_link_made_by_name_or_with_an_option_is_seen(checkout, guard, tmp_path):
    os.link(src=checkout / 'kept.py', dst=tmp_path / 'by name')
    os.link(checkout / 'kept.py', tmp_path / 'option', follow_symlinks=False)
    (tmp_path / 'way').symlink_to(checkout / 'kept.py')
    os.link(tmp_path / 'way', tmp_path / 'behind', follow_symlinks=True)
    os.link(tmp_path / 'way', tmp_path / 'the way itself', follow_symlinks=False)
    there = tmp_path.resolve()
    assert guard.left() == [
        f'kept.py is also {there / name}' for name in ('by name', 'option', 'behind')
    ], 'The guard sees each second name of the file, and not that of the symbolic link'


def test_a_source_that_has_gone_is_no_fault(checkout, guard, tmp_path):
    os.link(checkout / 'kept.py', tmp_path / 'second')
    (checkout / 'kept.py').unlink()
    end_of_a_test(guard)


def test_a_name_taken_away_or_replaced_is_no_fault(checkout, guard, tmp_path):
    os.link(checkout / 'kept.py', tmp_path / 'gone')
    (tmp_path / 'gone').unlink()
    os.link(checkout / 'kept.py', tmp_path / 'other')
    (tmp_path / 'new').write_text('another file')
    (tmp_path / 'new').replace(tmp_path / 'other')
    os.link(checkout / 'built.o', tmp_path / 'built')
    end_of_a_test(guard)


def test_the_helper_takes_its_names_away_after_a_failure(checkout, tmp_path):
    def failing():
        with second_names.second_names() as link:
            link(checkout / 'kept.py', tmp_path / 'second')
            assert (checkout / 'kept.py').stat().st_nlink == 2, 'The helper makes a second name'
            raise TimeoutError

    with pytest.raises(TimeoutError):
        failing()
    assert (checkout / 'kept.py').stat().st_nlink == 1, 'A failure leaves no second name'
