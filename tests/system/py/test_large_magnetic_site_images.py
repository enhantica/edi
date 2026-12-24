"""The slowest cases of a magnetic site counting the atoms its written operations make."""

from __future__ import annotations

from pathlib import Path

import pytest

from tests.integration.py import test_magnetic_site_images as images


def test_the_large_cases_are_named() -> None:
    assert len(images.LARGE) == 2, 'CeB6 and Ho2BaCuO5 are bundled magnetic examples'


@pytest.mark.parametrize('case', sorted(images.LARGE))
def test_a_large_bundled_magnetic_site_counts_its_written_images(
    tmp_path: Path, case: str
) -> None:
    images.check_bundled(tmp_path, case)


def test_the_children_of_nio_count_their_images(tmp_path: Path) -> None:
    images.check_children(tmp_path, 'nio')
