# SPDX-License-Identifier: BSD-3-Clause
"""The example collection stays readable for the last released edi.

An installed app downloads a changed example, so one written in a newer format would stop opening
for everybody who has not updated. The formats each release reads are its loaders' own limits.
"""

from __future__ import annotations

import zipfile
from pathlib import Path

import pytest

from tools.data import build_collection
from tools.release.versions import is_new, version_key

RELEASED = Path(__file__).parent / 'fixtures/released_projects'


def _archive(path: Path, files: dict[str, str]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, 'w') as zipped:
        for name, text in files.items():
            zipped.writestr(name, text)


@pytest.mark.parametrize(
    ('member', 'newest'),
    [
        ('project.edi', 3),
        ('structures/phase.edi', 4),
        ('experiments/pattern.edi', 7),
        ('analysis/analysis.edi', 7),
    ],
)
def test_a_project_file_newer_than_the_release_reads_is_named(tmp_path, member, newest):
    archive = tmp_path / 'projects/example.zip'
    _archive(archive, {f'example/{member}': f'data_x\n\n_edi.schema_version {newest}\n'})
    assert build_collection.newer_formats(tmp_path) == []
    _archive(archive, {f'example/{member}': f'data_x\n\n_edi.schema_version {newest + 1}\n'})
    (problem,) = build_collection.newer_formats(tmp_path)
    assert f'projects/example.zip: example/{member} is in format {newest + 1}' in problem
    assert f'edi {build_collection.LAST_RELEASE} reads' in problem


def test_a_single_file_and_a_later_block_are_read(tmp_path):
    file = tmp_path / 'experiments/example-banks.edi'
    file.parent.mkdir()
    file.write_text(
        'data_one\n_edi.schema_version 6\n\ndata_two\n_edi.schema_version 8\n', encoding='utf-8'
    )
    (problem,) = build_collection.newer_formats(tmp_path)
    assert problem.startswith('experiments/example-banks.edi is in format 8')


def test_a_scan_table_in_newer_units_is_named(tmp_path):
    archive = tmp_path / 'projects/scan.zip'
    table = 'scan/analysis/results.csv'
    _archive(archive, {table: 'file_path,a\none.xye,8\n'})
    assert build_collection.newer_formats(tmp_path) == []
    _archive(archive, {table: 'file_path,a,_edi.schema_version\none.xye,1,8\n'})
    (problem,) = build_collection.newer_formats(tmp_path)
    assert f'projects/scan.zip: {table} is in format 8' in problem


def test_the_limits_are_those_of_the_last_release():
    """A release adds its folder of saved projects; the limits above it are then renewed."""
    releases = [folder.name for folder in RELEASED.iterdir() if folder.is_dir()]
    assert max(filter(is_new, releases), key=version_key) == build_collection.LAST_RELEASE
    highest = dict.fromkeys(build_collection.RELEASE_READS, 0)
    for path in (RELEASED / build_collection.LAST_RELEASE).rglob('*.edi'):
        name = path.relative_to(RELEASED).as_posix()
        for _, kind, version in build_collection._formats(name, path.read_bytes()):
            highest[kind] = max(highest[kind], version)
    assert min(highest.values()) > 0
    assert all(highest[kind] <= limit for kind, limit in build_collection.RELEASE_READS.items())
