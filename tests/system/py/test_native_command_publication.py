"""The installed fit and engine calc commands preserve project ownership."""

import csv
import importlib
import os
import re
import select
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

from conftest import corpus_case_dir, crysta_reference_prefix
from tests.fixtures.project_output import command_publication
from tests.fixtures.project_output.command_publication import invoke, python_calc
from tests.system.py.test_calc_output_snapshot import (
    GRID,
    _powder,  # noqa: PLC2701
    _snapshot,  # noqa: PLC2701
    _symlink,  # noqa: PLC2701
)
from tests.system.py.test_command_publication import fit_source, machine_records, magnetic_command

command_fault = command_publication.command_fault
pytestmark = pytest.mark.skipif(
    os.name == 'nt', reason='The deterministic native rename observer uses POSIX library loading'
)


def native_cli():
    extension = importlib.import_module('edi._edi')
    default = Path(extension.__file__).resolve().parents[2] / 'cli/easydiffraction'
    path = Path(os.environ.get('EDI_NATIVE_CLI', default))
    assert path.is_file(), 'The installed fit test must use the matching compiled executable'
    return path


def installed_fit_command(source, output):
    return [native_cli(), 'fit', source, '--output', output, '--report', 'machine', '--threads', 1]


@pytest.mark.parametrize('source_name', ['source', 'shared.edi-save-previous'])
def test_installed_fit_publishes_only_after_scan_and_keeps_late_rival(
    tmp_path, command_fault, source_name
):
    source = fit_source(tmp_path / source_name, 'cosio-d20-scan-3f')
    rival = _powder(tmp_path / 'rival', cell='3.7', background='23')
    output, witness = tmp_path / 'shared', tmp_path / 'receipt'
    source_before, rival_before = _snapshot(source), _snapshot(rival)
    first_row = tmp_path / 'first.csv'
    args = installed_fit_command(source, output)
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
    executable = engine_cli()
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


def engine_cli():
    override = os.environ.get('E09_T58_CRYSTA_CLI')
    return Path(override) if override else crysta_reference_prefix() / 'bin/crysta'


def powder_for_both_engines(root, banks):
    authored = _powder(root / 'authored', banks=banks)
    source = root / 'project'
    edi.Project.load(authored).save_as(source)
    return source


def calc_command(writer, source):
    if writer == 'edi':
        return python_calc(source)
    return [engine_cli(), source, 'calc', '--verbosity', 'compact']


def finish(process):
    try:
        return process.communicate(timeout=10)
    except subprocess.TimeoutExpired:
        process.kill()
        process.communicate()
        raise


def receive_token(fd, expected):
    readable, _, _ = select.select([fd], [], [], 5)
    return bool(readable) and os.read(fd, 1) == expected


def overlap_at_move(first, second, path, command_fault, receipts, *, project=None):
    ready, ready_write = os.pipe()
    resume, resume_write = os.pipe()
    env = {
        **os.environ,
        'OMP_NUM_THREADS': '1',
        'EDI_COMMAND_PUBLICATION_TRACE': str(path.parent),
        **command_fault,
    }
    first_env = {
        **env,
        'EDI_COMMAND_PUBLICATION_RECEIPT': str(receipts[0]),
        'EDI_COMMAND_PUBLICATION_PAUSE_AT': str(path),
        'EDI_COMMAND_PUBLICATION_READY_FD': str(ready_write),
        'EDI_COMMAND_PUBLICATION_RESUME_FD': str(resume),
    }
    second_env = {**env, 'EDI_COMMAND_PUBLICATION_RECEIPT': str(receipts[1])}
    if project is not None:
        second_env.update(
            EDI_COMMAND_PUBLICATION_CONTENDER_PROJECT=str(project),
            EDI_COMMAND_PUBLICATION_CONTENDER_FD=str(ready_write),
        )
    with subprocess.Popen(
        list(map(str, first)),
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        env=first_env,
        pass_fds=(ready_write, resume),
    ) as parked:
        os.close(resume)
        try:
            assert receive_token(ready, b'w'), (
                'The first command must reach its public placement with a complete draft'
            )
            contender = subprocess.Popen(
                list(map(str, second)),
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                env=second_env,
                pass_fds=(ready_write,) if project is not None else (),
            )
            contention_seen = project is None or receive_token(ready, b'c')
        finally:
            os.close(ready)
            os.close(ready_write)
            os.close(resume_write)
        with contender:
            out, err = finish(contender)
        assert contention_seen, (
            'The contender must request the project write lock while the first calc is parked'
        )
        first_out, first_err = finish(parked)
    assert parked.returncode == 0, f'The first command must finish its publication: {first_err}'
    if project is not None:
        assert contender.returncode == 0, (
            f'The contending calc must publish on its first try: {err}'
        )
    elif contender.returncode != 0:
        assert re.search(r'busy|locked|another (?:run|writer)', err, re.IGNORECASE), (
            f'A competing command may refuse only with an explicit ownership diagnostic: {err}'
        )
        retry = invoke(
            second,
            **command_fault,
            EDI_COMMAND_PUBLICATION_TRACE=str(path.parent),
            EDI_COMMAND_PUBLICATION_RECEIPT=str(receipts[1]),
        )
        assert retry.returncode == 0, (
            f'The second command must publish after release: {retry.stderr}'
        )
        out = retry.stdout
    return first_out, out


def draft_paths(receipt, public_paths):
    paths = {}
    assert receipt.is_file(), 'The publication observer must record the public move'
    for line in receipt.read_text().splitlines():
        before, after = map(Path, line.split('\t'))
        if after in public_paths:
            paths[after] = before
    assert paths.keys() == public_paths, 'Each command must place every public document'
    return set(paths.values())


@pytest.mark.parametrize(
    ('first', 'second'),
    [('edi', 'edi'), ('crysta', 'crysta'), ('edi', 'crysta'), ('crysta', 'edi')],
)
@pytest.mark.parametrize('grouped', [False, True], ids=['separate-documents', 'grouped-document'])
def test_in_place_calc_draft_paths_belong_to_one_run(
    tmp_path, command_fault, first, second, grouped
):
    source = powder_for_both_engines(tmp_path, ('east', 'west'))
    east, west = (source / f'experiments/{name}.edi' for name in ('east', 'west'))
    public_paths = {east, west}
    if grouped:
        east.write_bytes(east.read_bytes() + b'\n' + west.read_bytes())
        west.unlink()
        public_paths.remove(west)
    receipts = [tmp_path / f'moves-{index}' for index in range(2)]
    records = overlap_at_move(
        calc_command(first, source),
        calc_command(second, source),
        east,
        command_fault,
        receipts,
        project=source,
    )
    assert all(machine_records(record) == ['calc'] for record in records), (
        'Each run must report exactly one calculation after publication'
    )
    expected_points = f'n_points={2 * len(GRID)}'
    assert all(expected_points in record.splitlines() for record in records), (
        f'Both commands must report the complete project ({expected_points}): {records}'
    )
    first_drafts, second_drafts = [draft_paths(receipt, public_paths) for receipt in receipts]
    assert first_drafts.isdisjoint(second_drafts), (
        'Overlapping calculations must publish from independently owned drafts'
    )
    reopened = edi.Project.load(source)
    expected_experiments = ['east'] if grouped else ['east', 'west']
    assert reopened.experiments.names == expected_experiments, (
        'The completed publication must preserve the authored experiment grouping'
    )
    if grouped:
        assert [dataset.name for dataset in reopened.experiments['east'].datasets] == [
            'east',
            'west',
        ], 'The grouped experiment must retain both authored datasets'
    series_per_block = {}
    for path in sorted(public_paths):
        for block in re.split(r'^data_', path.read_text(), flags=re.MULTILINE)[1:]:
            name, _, body = block.partition('\n')
            series_per_block.setdefault(name, []).append(body.count('_data_calc.intensity_calc\n'))
    assert series_per_block == {'east': [1], 'west': [1]}, (
        'Each authored block must contain exactly one calculated series'
    )


@pytest.mark.parametrize('driver', ['edi', 'crysta'])
@pytest.mark.parametrize('linked', [False, True], ids=['ordinary', 'linked'])
def test_calc_preserves_competing_drafts_and_backups(tmp_path, command_fault, driver, linked):
    source = powder_for_both_engines(tmp_path, ('east', 'west'))
    shared = tmp_path / 'shared'
    folder = source / 'experiments'
    if linked:
        folder.rename(shared)
        _symlink(shared, folder)
    predecessor = source / ('.east.edi.tmp' if linked else 'experiments/east.edi.tmp')
    predecessor.write_bytes(b'Another run owns these draft bytes\n')
    backup = (shared if linked else folder) / 'east.edi.old'
    backup.write_bytes(b'Another run owns these rollback bytes\n')
    before, shared_before = _snapshot(source), _snapshot(shared)
    receipt = tmp_path / 'moves'
    result = invoke(
        calc_command(driver, source),
        **command_fault,
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
        EDI_COMMAND_PUBLICATION_SECOND='/experiments/west.edi',
    )
    assert (
        receipt.is_file() and receipt.read_text() == 'second experiment replacement refused\n'
    ), f'The forward write must reach the second document: {result.stderr}'
    assert result.returncode != 0 and machine_records(result.stdout) == ['error'], (
        'A write refusal must leave one terminal failure for the whole command'
    )
    assert (_snapshot(source), _snapshot(shared)) == (before, shared_before), (
        'The command must preserve the project, its input links, and competing recovery files'
    )


@pytest.mark.parametrize('driver', ['edi', 'crysta'])
def test_calc_restores_other_documents_after_a_rollback_refusal(tmp_path, command_fault, driver):
    source = powder_for_both_engines(tmp_path, ('alpha', 'east', 'west'))
    public = {path.name: path for path in (source / 'experiments').glob('*.edi')}
    before = {name: path.read_bytes() for name, path in public.items()}
    receipt = tmp_path / 'moves'
    result = invoke(
        calc_command(driver, source),
        **command_fault,
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
        EDI_COMMAND_PUBLICATION_SECOND='/experiments/west.edi',
        EDI_COMMAND_PUBLICATION_RESTORE='/experiments/east.edi',
    )
    assert receipt.read_text().splitlines() == [
        'second experiment replacement refused',
        'earlier experiment restoration refused',
    ], 'The command must reach both the forward-write refusal and the restoration refusal'
    assert result.returncode != 0 and machine_records(result.stdout) == ['error'], (
        'A failed rollback must still produce one terminal command error'
    )
    assert all(
        public[name].is_file() and public[name].read_bytes() == before[name]
        for name in ('alpha.edi', 'west.edi')
    ), 'A refused rollback of one document must still restore every other document'
    restored = (
        public['east.edi'].is_file() and public['east.edi'].read_bytes() == before['east.edi']
    )
    if not restored:
        copies = [
            path
            for path in tmp_path.rglob('*')
            if path.is_file() and path.read_bytes() == before['east.edi']
        ]
        assert 'east.edi' in result.stderr and any(
            str(path) in result.stderr for path in copies
        ), 'A failed restoration must identify the affected document and its intact recovery copy'


@pytest.mark.parametrize('arrival', ['directory', 'replacement-file'])
def test_installed_fit_keeps_parent_entry_owned_by_a_rival(tmp_path, command_fault, arrival):
    source = fit_source(tmp_path / 'source')
    before = _snapshot(source)
    parent = tmp_path / 'results'
    output = parent / 'fit'
    receipt = tmp_path / 'moves'
    race = (
        'EDI_COMMAND_PUBLICATION_RIVAL_PARENT'
        if arrival == 'directory'
        else 'EDI_COMMAND_PUBLICATION_REPLACEMENT_FILE'
    )
    result = invoke(
        installed_fit_command(source, output),
        **command_fault,
        **{race: str(parent)},
        EDI_COMMAND_PUBLICATION_FIRST_SAVE_PARENT=str(parent) + '/',
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
    )
    events = receipt.read_text().splitlines() if receipt.is_file() else []
    assert 'project publication refused' in events, (
        f'The initial save must reach the controlled refusal: {result.stderr}'
    )
    if arrival == 'directory':
        assert events[:1] == ['rival created the empty parent'], (
            'A competing writer must create the parent before the installed fit can claim it'
        )
    assert result.returncode != 0 and not output.exists() and _snapshot(source) == before, (
        'The installed fit must fail without publishing or touching its input'
    )
    if 'rival replaced the empty parent with a file' in events:
        assert parent.is_file() and parent.read_bytes() == b'Other writer saved here\n', (
            'Removal of an empty directory must preserve a replacement file at its name'
        )
    else:
        assert parent.is_dir() and not list(parent.iterdir()), (
            'When cleanup keeps the parent, the remaining directory must contain no partial stage'
        )


def test_installed_fit_names_permission_refusal_and_retains_stage(tmp_path, command_fault):
    source = fit_source(tmp_path / 'source', 'cosio-d20-scan-3f')
    before = _snapshot(source)
    parent = tmp_path / 'results'
    parent.mkdir()
    target, receipt, prefix = parent / 'fit', tmp_path / 'moves', tmp_path / 'first.csv'
    try:
        result = invoke(
            installed_fit_command(source, target),
            **command_fault,
            EDI_COMMAND_PUBLICATION_OUTPUT=str(target),
            EDI_COMMAND_PUBLICATION_READ_ONLY=str(parent),
            EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
            EDI_COMMAND_PUBLICATION_PREFIX=str(prefix),
        )
    finally:
        parent.chmod(0o755)
    assert receipt.read_text().splitlines() == [
        'first scan row committed',
        'results parent became read-only after stage save',
    ], 'The observer must revoke public-directory writes after the fitted stage is saved'
    assert result.returncode != 0 and machine_records(result.stdout) == ['error'], (
        'The installed fit must report one terminal failure after the move is refused'
    )
    stages = [
        path.parent.parent
        for path in parent.glob('*/analysis/results.csv')
        if path.read_bytes().startswith(prefix.read_bytes())
    ]
    assert len(stages) == 1 and str(stages[0]) in result.stderr and _snapshot(source) == before, (
        'The operator must get the intact, reopenable recovery project and unchanged source'
    )
    assert edi.Project.load(stages[0]).experiments and not target.exists(), (
        'A refused move must retain the fitted stage and leave the public destination absent'
    )
    assert 'permission' in result.stderr.lower(), (
        'The installed fit must name the permission error when no competitor took the destination'
    )


@pytest.mark.parametrize('linked', [False, True], ids=['direct', 'aliased'])
def test_installed_fit_refuses_output_inside_its_source(tmp_path, linked):
    source = fit_source(tmp_path / 'source')
    before = _snapshot(source)
    parent = _symlink(source, tmp_path / 'alias') if linked else source
    output = parent / 'copy'
    result = invoke(installed_fit_command(source, output))
    assert result.returncode != 0 and str(output) in result.stderr, (
        'The installed fit must identify and refuse a destination inside its input tree'
    )
    assert _snapshot(source) == before, 'Refusal must preserve every byte of the input project'


@pytest.mark.parametrize('suffix', ['zip', 'h5'])
def test_fresh_archive_retries_after_its_parent_disappears(tmp_path, command_fault, suffix):
    args = magnetic_command(tmp_path / 'source')
    parent = tmp_path / 'results'
    parent.mkdir()
    output, receipt = parent / f'project.{suffix}', tmp_path / 'moves'
    result = invoke(
        [sys.executable, '-m', 'edi', *args, '--output', output],
        **command_fault,
        EDI_COMMAND_PUBLICATION_DISAPPEARING_PARENT=str(parent),
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
    )
    assert receipt.is_file(), f'The observer must reach archive staging: {result.stderr}'
    assert receipt.read_text() == 'previous writer removed its empty parent\n', (
        'The previous writer must remove the empty archive parent during native staging'
    )
    assert result.returncode == 0 and len(edi.Project.load(output).structures) > 1, (
        'Fresh archive publication must recover its parent and publish the added candidate'
    )


@pytest.mark.parametrize(
    ('operation', 'suffix'),
    [
        ('save', 'zip'),
        ('save', 'h5'),
        ('save-as', 'zip'),
        ('save-as', 'h5'),
        ('fit', 'h5'),
        ('magnetic', 'h5'),
    ],
)
def test_archive_writers_keep_the_competing_draft_on_refusal(
    tmp_path, command_fault, operation, suffix
):
    source = tmp_path / 'source'
    if operation == 'magnetic':
        args = magnetic_command(source)
    elif operation == 'fit':
        fit_source(source)
    else:
        _powder(source)
    archive = tmp_path / f'shared.{suffix}'
    edi.Project.load(source).save_as(archive)
    before = archive.read_bytes()
    rival = archive.with_name(archive.name + '.edi-staged')
    rival_bytes = b'Another session is still writing its draft\n'
    rival.write_bytes(rival_bytes)
    receipt = tmp_path / 'moves'
    if operation == 'magnetic':
        args[2] = str(archive)
        command = [sys.executable, '-m', 'edi', *args]
    elif operation == 'fit':
        command = [sys.executable, '-m', 'edi', 'fit', archive, '--report', 'machine']
    else:
        argument = archive if operation == 'save' else source
        method = 'project.save()' if operation == 'save' else 'project.save_as(sys.argv[2])'
        script = f'import edi, sys; project = edi.Project.load(sys.argv[1]); {method}'
        command = [sys.executable, '-c', script, argument, archive]
    result = invoke(
        command,
        **command_fault,
        EDI_COMMAND_PUBLICATION_ARCHIVE=str(archive),
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
    )
    assert receipt.is_file(), f'The archive route must reach its final placement: {result.stderr}'
    assert receipt.read_text() == 'project publication refused\n', (
        'The observation must include the controlled archive publication refusal'
    )
    assert result.returncode != 0 and archive.read_bytes() == before, (
        'A failed archive save must leave the existing archive byte-identical'
    )
    assert rival.is_file() and rival.read_bytes() == rival_bytes, (
        'An archive writer must preserve the draft already owned by another run'
    )


@pytest.mark.parametrize('suffix', ['zip', 'h5'])
def test_overlapping_archive_save_and_save_as_use_private_drafts(tmp_path, command_fault, suffix):
    source = _powder(tmp_path / 'first', background='7')
    other = _powder(tmp_path / 'second', background='23')
    archive = tmp_path / f'shared.{suffix}'
    edi.Project.load(source).save_as(archive)
    save = (
        'import edi, sys; project = edi.Project.load(sys.argv[1]); '
        "project.experiments['east'].background_terms[0].coef.value = 11; project.save()"
    )
    save_as = 'import edi, sys; edi.Project.load(sys.argv[1]).save_as(sys.argv[2])'
    receipts = [tmp_path / f'moves-{index}' for index in range(2)]
    overlap_at_move(
        [sys.executable, '-c', save, archive],
        [sys.executable, '-c', save_as, other, archive],
        archive,
        command_fault,
        receipts,
    )
    first_drafts, second_drafts = [draft_paths(receipt, {archive}) for receipt in receipts]
    assert first_drafts.isdisjoint(second_drafts), (
        'Save and Save As must publish complete files from separate private drafts'
    )
    project = edi.Project.load(archive)
    assert project.experiments['east'].background_terms[0].coef.value in {11, 23}, (
        'A reopened archive must contain a complete model saved by one of the writers'
    )
