# SPDX-License-Identifier: BSD-3-Clause
"""Keep tests from leaving second names (hard links) on the repository's files.

The assistant takes no file with a second name, so one left behind makes a later test fail.
"""

import functools
import os
import subprocess
from collections.abc import Callable, Iterator
from contextlib import contextmanager
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]


@contextmanager
def second_names() -> Iterator[Callable]:
    """Give a function like os.link whose names are taken away at the end, also after a failure."""
    made = []

    def link(source: str | Path, target: str | Path) -> None:
        os.link(source, target)
        made.append(Path(target))

    try:
        yield link
    finally:
        for target in made:
            target.unlink(missing_ok=True)


def named(path: Path) -> Path:
    """Give the full name of a file, which may itself be a symbolic link."""
    return Path(os.path.realpath(path.parent)) / path.name


def same(source: Path, target: Path) -> bool:
    """Whether both names are still there and stand for one file."""
    try:
        return os.path.samestat(source.lstat(), target.lstat())
    except FileNotFoundError:
        return False


def tracked(files: list[Path]) -> set[Path]:
    """Those of the files that Git keeps in this checkout."""
    inside = [str(file.relative_to(ROOT)) for file in files if file.is_relative_to(ROOT)]
    if not inside or not (ROOT / '.git').exists():
        return set()
    listed = subprocess.check_output(['git', 'ls-files', '-z', '--', *inside], cwd=ROOT)
    return {ROOT / os.fsdecode(name) for name in listed.split(b'\0') if name}


class SecondNames:
    """Remembers what Python links during a test, and fails the test that leaves such a name."""

    def __init__(self) -> None:
        self.made: list[tuple[Path, Path]] = []
        self.patch = pytest.MonkeyPatch()

    def pytest_sessionstart(self) -> None:
        link = os.link

        @functools.wraps(link)
        def remembered(src: str | Path, dst: str | Path, **options: object) -> None:
            link(src, dst, **options)
            # A path that starts at an open folder (the two dir_fd options) has no full name here.
            if options.get('src_dir_fd') is None and options.get('dst_dir_fd') is None:
                source, target = (named(Path(os.fsdecode(name))) for name in (src, dst))
                if not same(source, target):  # the link went to the file behind a symbolic link
                    source = Path(os.path.realpath(source))
                self.made.append((source, target))

        self.patch.setattr(os, 'link', remembered)

    def pytest_sessionfinish(self) -> None:
        self.patch.undo()

    def left(self) -> list[str]:
        """The files of the repository that still have a name made since the last call."""
        made, self.made = self.made, []
        still = [
            (source, target)
            for source, target in made
            if source.is_relative_to(ROOT) and same(source, target)
        ]
        kept = tracked(sorted({source for source, _ in still}))
        return [
            f'{source.relative_to(ROOT)} is also {target}'
            for source, target in still
            if source in kept
        ]

    @pytest.hookimpl(wrapper=True, tryfirst=True)
    def pytest_runtest_teardown(self) -> Iterator:
        try:
            result = yield
        finally:
            left = self.left() if self.made else []
        if left:
            pytest.fail(
                f'The test leaves {len(left)} second names on files of the repository: '
                + '; '.join(left[:5]),
                pytrace=False,
            )
        return result


def pytest_configure(config: pytest.Config) -> None:
    config.pluginmanager.register(SecondNames())
