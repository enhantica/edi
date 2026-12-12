"""The installed fit and engine calc commands preserve project ownership."""

import csv
import importlib
import os
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

from conftest import corpus_case_dir, crysta_reference_prefix
from tests.system.py.test_calc_output_snapshot import (
    _powder,  # noqa: PLC2701
    _snapshot,  # noqa: PLC2701
)
from tests.system.py.test_command_publication import fit_source, machine_records

ROOT = Path(__file__).resolve().parents[3]
pytestmark = pytest.mark.skipif(
    os.name == 'nt', reason='The deterministic native rename observer uses POSIX library loading'
)


@pytest.fixture(scope='module')
def command_fault(tmp_path_factory):
    directory = tmp_path_factory.mktemp('command-publication')
    library = directory / ('publication.dylib' if sys.platform == 'darwin' else 'publication.so')
    cc = shutil.which('cc') or shutil.which('x86_64-conda-linux-gnu-cc')
    assert cc, 'The pinned toolchain must have a C compiler for the native rename witness'
    subprocess.run(
        [
            cc,
            '-shared',
            '-fPIC',
            str(ROOT / 'tests/fixtures/project_output/command_publication.c'),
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


def native_cli():
    extension = importlib.import_module('edi._edi')
    default = Path(extension.__file__).resolve().parents[2] / 'cli/easydiffraction'
    path = Path(os.environ.get('EDI_NATIVE_CLI', default))
    assert path.is_file(), 'The installed fit test must use the matching compiled executable'
    return path


def invoke(args, **environment):
    return subprocess.run(
        list(map(str, args)),
        capture_output=True,
        text=True,
        check=False,
        timeout=20,
        env={**os.environ, 'OMP_NUM_THREADS': '1', **environment},
    )


@pytest.mark.parametrize('source_name', ['source', 'shared.edi-save-previous'])
def test_installed_fit_publishes_only_after_scan_and_keeps_late_rival(
    tmp_path, command_fault, source_name
):
    source = fit_source(tmp_path / source_name, 'cosio-d20-scan-3f')
    rival = _powder(tmp_path / 'rival', cell='3.7', background='23')
    output, witness = tmp_path / 'shared', tmp_path / 'receipt'
    source_before, rival_before = _snapshot(source), _snapshot(rival)
    first_row = tmp_path / 'first.csv'
    args = [native_cli(), 'fit', source, '--output', output, '--report', 'machine', '--threads', 1]
    result = invoke(
        args,
        **command_fault,
        EDI_COMMAND_PUBLICATION_OUTPUT=str(output),
        EDI_COMMAND_PUBLICATION_RIVAL=str(rival),
        EDI_COMMAND_PUBLICATION_RECEIPT=str(witness),
        EDI_COMMAND_PUBLICATION_PREFIX=str(first_row),
        EDI_COMMAND_PUBLICATION_DISPLACED=str(tmp_path / 'premature-output'),
    )
    assert (
        witness.is_file() and 'rival arrived after first committed row' in witness.read_text()
    ), 'The installed executable must commit a real scan row before the competing project arrives'
    assert len(list(csv.DictReader(first_row.read_text().splitlines()))) == 1, (
        'The native custody probe must observe the first complete result row'
    )
    defects = []
    if 'public project absent during scan' not in witness.read_text():
        defects.append('the public destination was already visible during the installed fit')
    if _snapshot(source) != source_before:
        defects.append('the fit changed its source or removed its recovery sibling')
    if _snapshot(output) != rival_before:
        defects.append('final fit persistence changed the rival project')
    if result.returncode == 0 or machine_records(result.stdout) != ['error']:
        defects.append('the installed CLI did not return one terminal publication error')
    recoveries = [
        path.parent.parent
        for path in tmp_path.glob('*/analysis/results.csv')
        if path.parent.parent != output and path.read_bytes().startswith(first_row.read_bytes())
    ]
    if not any(str(path) in result.stderr for path in recoveries):
        defects.append('the installed CLI did not report the surviving scan project')
    assert not defects, 'The installed fit must keep the actual publication outcome: ' + '; '.join(
        defects
    )
    assert any(edi.Project.load(path).experiments for path in recoveries), (
        'A reported native recovery must reopen with a real project model'
    )


def test_engine_cli_in_place_calc_does_not_leave_one_updated_experiment(tmp_path, command_fault):
    case = corpus_case_dir('ncaf-wish-2bank-s3')
    path = shutil.copytree(case / 'project', tmp_path / 'source')
    control = shutil.copytree(path, tmp_path / 'control')
    before = _snapshot(path)
    override = os.environ.get('E09_T58_CRYSTA_CLI')
    executable = Path(override) if override else crysta_reference_prefix() / 'bin/crysta'
    baseline = invoke([executable, control, 'calc', '--verbosity', 'compact'])
    assert baseline.returncode == 0 and all(
        b'_data_calc.' in experiment.read_bytes()
        for experiment in (control / 'experiments').glob('*.edi')
    ), 'The engine CLI control must write both experiment documents'
    witness = tmp_path / 'receipt'
    result = invoke(
        [executable, path, 'calc', '--verbosity', 'compact'],
        **command_fault,
        EDI_COMMAND_PUBLICATION_RECEIPT=str(witness),
        EDI_COMMAND_PUBLICATION_SECOND='/wish_5_6.edi',
    )
    assert (
        witness.is_file() and witness.read_text() == 'second experiment replacement refused\n'
    ), 'The fault must reach the engine CLI second experiment replacement'
    assert _snapshot(path) == before, 'Refused engine calc must preserve every experiment document'
    assert result.returncode != 0 and machine_records(result.stdout) == ['error'], (
        'The engine CLI must report a single terminal error for the failed update'
    )
