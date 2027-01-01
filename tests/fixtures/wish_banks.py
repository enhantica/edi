"""Resolve historical WISH bank keys to the native blocks that now hold their bytes."""

import shutil
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.project_categories.historical_bytes import native_edi_bytes
from tools.testing.project_fixtures import fixed_source_path

ROOT = Path(__file__).resolve().parents[2]
PROJECT = Path('docs/user/cli/pd-neut-tof_ncaf-wish-5bank_start-5/project')
BANKS = ('wish_1_10', 'wish_2_9', 'wish_3_8', 'wish_4_7', 'wish_5_6')
EXPERIMENT = Path('experiments/wish.edi')
DATASET = 'wish'


def bank_paths(project):
    return tuple(project / 'experiments' / f'{name}.edi' for name in BANKS)


def unpack(data):
    """Check the WISH layout and project each bank onto its frozen byte reference."""
    blocks = experiment_blocks.unpack(data)
    assert tuple(blocks) == BANKS, (
        'The packed WISH experiment preserves exactly the five original bank block IDs in order'
    )
    assert all(blocks[name].endswith(b'\n') for name in BANKS[:-1]), (
        'WISH bank blocks have a separate joining newline'
    )
    return {
        bank: experiment_blocks.historical_bank_bytes(block, DATASET)
        for bank, block in blocks.items()
    }


def read_banks(project, *, saved=False):
    packed = project / EXPERIMENT
    assert sorted(packed.parent.rglob('*.edi')) == [packed], (
        'The WISH project has one physical experiment file for its five bank blocks'
    )
    data = packed.read_bytes()
    return unpack(native_edi_bytes(data) if saved else data)


def read_source(path, *, root=ROOT):
    for relative in (PROJECT, fixed_source_path(PROJECT)):
        project = root / relative
        if path in bank_paths(project):
            return read_banks(project)[path.stem]
    return experiment_blocks.read_source(path, root=root)


def source_files(project):
    return experiment_blocks.source_files(project)


def expanded_copy(project, destination):
    """Present a real packed save to the original per-bank byte observers."""
    blocks = read_banks(project, saved=True)
    shutil.copytree(project, destination)
    (destination / EXPERIMENT).unlink()
    for path in bank_paths(destination):
        path.write_bytes(blocks[path.stem])
    return destination
