"""POSIX filesystem witnesses shared by the command publication tests."""

import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest


@pytest.fixture(scope='module')
def command_fault(tmp_path_factory):
    if os.name == 'nt':
        pytest.skip('The native rename interposer requires POSIX library loading')
    directory = tmp_path_factory.mktemp('command-publication')
    library = directory / ('publication.dylib' if sys.platform == 'darwin' else 'publication.so')
    cc = shutil.which('cc') or shutil.which('x86_64-conda-linux-gnu-cc')
    assert cc, 'The pinned toolchain must have a C compiler for the native rename witness'
    subprocess.run(
        [
            cc,
            '-shared',
            '-fPIC',
            str(Path(__file__).with_suffix('.c')),
            '-o',
            str(library),
            *([] if sys.platform == 'darwin' else ['-ldl']),
        ],
        capture_output=True,
        text=True,
        check=True,
        timeout=20,
    )
    return {'DYLD_INSERT_LIBRARIES' if sys.platform == 'darwin' else 'LD_PRELOAD': str(library)}


def project_lock_file(project):
    # Match the POSIX name used by Crysta's project_lock_path (edi ADR-0137).
    key = 14695981039346656037
    for byte in os.fsencode(project.resolve()):
        key = ((key ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return Path('/tmp') / f'crysta-locks-{os.getuid()}' / f'crysta-project-{key:016x}.lock'


def invoke(args, **environment):
    return subprocess.run(
        list(map(str, args)),
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
        env={**os.environ, 'OMP_NUM_THREADS': '1', **environment},
    )


def python_calc(source):
    return [sys.executable, '-m', 'edi', 'calc', source, '--report', 'machine']


def refuse_second_calc_document(source, command_fault, receipt):
    result = invoke(
        python_calc(source),
        **command_fault,
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
        EDI_COMMAND_PUBLICATION_FIRST='/experiments/east.edi',
        EDI_COMMAND_PUBLICATION_SECOND='/experiments/west.edi',
    )
    assert receipt.is_file() and receipt.read_text().splitlines() == [
        'first experiment replaced',
        'second experiment replacement refused',
    ], 'The native writer must replace the first document before the second replacement is refused'
    return result
