"""Resolve historical WISH bank keys to the native blocks that now hold their bytes."""

import shutil
from pathlib import Path

from tests.fixtures.project_categories.historical_bytes import native_edi_bytes

ROOT = Path(__file__).resolve().parents[2]
PROJECT = Path('docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-5/project')
BANKS = ('wish_1_10', 'wish_2_9', 'wish_3_8', 'wish_4_7', 'wish_5_6')
EXPERIMENT = Path('experiments/wish.edi')


def bank_paths(project):
    return tuple(project / 'experiments' / f'{name}.edi' for name in BANKS)


def unpack(data):
    """Remove only the four separators added by the WISH grouping commit."""
    first, *following = data.split(b'\ndata_')
    blocks = [first, *(b'data_' + block for block in following)]
    assert [block.partition(b'\n')[0] for block in blocks] == [
        f'data_{name}'.encode() for name in BANKS
    ], 'The packed WISH experiment preserves exactly the five original bank block IDs in order'
    assert all(block.endswith(b'\n') for block in blocks[:-1]), (
        'WISH bank blocks have a separate joining newline'
    )
    return dict(zip(BANKS, blocks, strict=True))


def read_banks(project, *, saved=False):
    packed = project / EXPERIMENT
    assert sorted(packed.parent.rglob('*.edi')) == [packed], (
        'The WISH project has one physical experiment file for its five bank blocks'
    )
    data = packed.read_bytes()
    return unpack(native_edi_bytes(data) if saved else data)


def read_source(path, *, root=ROOT):
    project = root / PROJECT
    if path in bank_paths(project):
        return read_banks(project)[path.stem]
    return path.read_bytes()


def source_files(project):
    for path in project.rglob('*'):
        if path == project / EXPERIMENT:
            yield from bank_paths(project)
        elif path.is_file():
            yield path


def expanded_copy(project, destination):
    """Present a real packed save to the original per-bank byte observers."""
    blocks = read_banks(project, saved=True)
    shutil.copytree(project, destination)
    (destination / EXPERIMENT).unlink()
    for path in bank_paths(destination):
        path.write_bytes(blocks[path.stem])
    return destination
