"""Drive From file with independently authored NeXus signals."""

import itertools
import json
import os
import subprocess
from pathlib import Path

import pytest

from tests.integration.app.online_load_host import run_online_host

ROOT = Path(__file__).resolve().parents[3]
AXIS = (10, 11, 12, 13, 14)
INTENSITIES = (
    (11, 37, 89, 46, 19),
    (17, 47, 98, 63, 23),
    (22, 58, 109, 71, 29),
)


def write_nexus(directory, name, signal, shape):
    # The legacy DanMAX layout is a NeXus format used for both individual patterns and series.
    tool = (
        ROOT
        / '.pixi/envs/h5tools'
        / ('Library/bin/h5import.exe' if os.name == 'nt' else 'bin/h5import')
    )
    assert tool.is_file(), 'NeXus fixture creation requires the locked HDF5 tools'
    command = [str(tool)]
    for dataset, values, dimensions in (('2th', AXIS, (len(AXIS),)), ('I', signal, shape)):
        data = directory / f'{name}-{dataset}.txt'
        config = data.with_suffix('.conf')
        data.write_text(' '.join(f'{value}.0' for value in values) + '\n')
        config.write_text(
            f'PATH entry/data1d/{dataset}\n'
            'INPUT-CLASS TEXTFP\nINPUT-SIZE 64\n'
            f'RANK {len(dimensions)}\nDIMENSION-SIZES {" ".join(map(str, dimensions))}\n'
            'OUTPUT-CLASS FP\nOUTPUT-SIZE 64\n'
        )
        command.extend((str(data), '-c', str(config)))
    file = directory / f'{name}.nxs'
    result = subprocess.run(
        [*command, '-o', str(file)], capture_output=True, text=True, timeout=5, check=False
    )
    assert result.returncode == 0 and file.is_file(), (
        'The independent HDF5 writer must create the specified NeXus arrays: ' + result.stderr
    )
    return file.as_uri()


@pytest.fixture(scope='module')
def nexus_menu(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('nexus-from-file')
    files = mailbox / 'inputs'
    files.mkdir()
    series = write_nexus(
        files, 'series', itertools.chain.from_iterable(INTENSITIES), (len(INTENSITIES), len(AXIS))
    )
    single = write_nexus(files, 'single', INTENSITIES[0], (len(AXIS),))
    (mailbox / 'nexus.json').write_text(
        json.dumps({
            'directory': files.as_uri(),
            'series': series,
            'single': single,
            'patterns': [list(zip(AXIS, row, strict=True)) for row in INTENSITIES],
        })
    )
    with run_online_host(
        mailbox, load_groups_only=True, session_type='NexusFromFileSession'
    ) as host:
        yield host


def test_from_file_hint_includes_the_dialog_formats(nexus_menu):
    nexus_menu.check('nexus_formats')


@pytest.mark.parametrize('choice', ['series', 'first', 'single'])
def test_from_file_loads_the_requested_nexus_patterns(nexus_menu, choice):
    nexus_menu.check('nexus_load', choice)
