"""The installed fit and engine calc commands preserve project ownership."""

import csv
import importlib
import json
import os
import re
import select
import shlex
import shutil
import subprocess
import sys
import zipfile
from contextlib import contextmanager
from pathlib import Path

import edi
import pytest

from conftest import corpus_case_dir, crysta_reference_prefix
from tests.fixtures.project_output import command_publication
from tests.fixtures.project_output.command_publication import (
    invoke,
    project_lock_file,
    python_calc,
)
from tests.system.py.test_calc_output_snapshot import (
    BANK,
    CELL,
    GRID,
    OBSERVED,
    _link_measurements,  # noqa: PLC2701
    _powder,  # noqa: PLC2701
    _series,  # noqa: PLC2701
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


def assert_project_lock_held(project):
    import fcntl  # noqa: PLC0415 - Windows has no POSIX flock

    path = project_lock_file(project)
    assert path.is_file(), f'The native publisher must open the lock file for {project}'
    with path.open('rb') as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return
    pytest.fail(f'The publisher must hold the project lock while placing files in {project}')


def receive_token(fd, expected):
    readable, _, _ = select.select([fd], [], [], 10)
    return bool(readable) and os.read(fd, 1) in expected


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
            EDI_COMMAND_PUBLICATION_CONTENDER_LOCK=str(project_lock_file(project)),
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
            if project is not None:
                assert_project_lock_held(project)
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
            'The contender must request the project lock while the first calc is parked'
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


@contextmanager
def park_before_move(arguments, destination, command_fault, **witness):
    ready, ready_write = os.pipe()
    resume, resume_write = os.pipe()
    environment = {
        **os.environ,
        'OMP_NUM_THREADS': '1',
        **command_fault,
        **witness,
        'EDI_COMMAND_PUBLICATION_PAUSE_AT': str(destination),
        'EDI_COMMAND_PUBLICATION_READY_FD': str(ready_write),
        'EDI_COMMAND_PUBLICATION_RESUME_FD': str(resume),
    }
    with (
        os.fdopen(ready, 'rb') as signal,
        os.fdopen(ready_write, 'wb') as signal_child,
        os.fdopen(resume, 'rb') as release_child,
        os.fdopen(resume_write, 'wb') as release,
        subprocess.Popen(
            list(map(str, arguments)),
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=environment,
            pass_fds=(signal_child.fileno(), release_child.fileno()),
        ) as process,
    ):
        try:
            signal_child.close()
            release_child.close()
            assert receive_token(signal.fileno(), b'w'), (
                f'The writer must reach native placement at {destination} before the follow-up'
            )
            yield process, release
        finally:
            release.close()
            if process.returncode is None:
                finish(process)


def park_project_writer(source, writer, command_fault, *, linked=False):
    experiments = source / 'experiments'
    witness = {'EDI_COMMAND_PUBLICATION_PAUSE_LINK_FOLDER': str(experiments)} if linked else {}
    return park_before_move(
        calc_command(writer, source), experiments / 'east.edi', command_fault, **witness
    )


@pytest.mark.parametrize('follow_up', ['retry', 'load'])
def test_interrupted_folder_save_keeps_the_complete_earlier_project(
    tmp_path, command_fault, follow_up
):
    source = powder_for_both_engines(tmp_path, ('east', 'west'))
    monitor = source / 'analysis/beam-monitor.txt'
    monitor.write_bytes(b'beam monitor counts: 28 31 27\n')
    still_open = edi.Project.load(source)
    still_open.save()
    assert monitor.is_file(), 'An ordinary Save carries the authored beam monitor file forward'
    before = _snapshot(source)
    worker = Path(command_publication.__file__).with_name('save_worker.py')
    args = [sys.executable, worker, 'edi', 'save', source]

    with park_before_move(args, source, command_fault) as (writer, _):
        assert_project_lock_held(source)
        assert not source.exists(), 'Stop the folder Save after it moves its earlier tree aside'
        assert any(_snapshot(path.parent) == before for path in tmp_path.rglob('project.edi')), (
            'At the interruption the complete original project must exist beside its public path'
        )
        writer.kill()
        finish(writer)

    if follow_up == 'retry':
        still_open.metadata.name = 'Saved again after interruption'
        still_open.save()
        project = edi.Project.load(source)
        assert project.name == 'Saved again after interruption', (
            'Retrying from the still-open project must commit its intended metadata change'
        )
        after = _snapshot(source)
        assert {k: v for k, v in after.items() if k != Path('project.edi')} == {
            k: v for k, v in before.items() if k != Path('project.edi')
        }, 'Retrying Save must carry forward every earlier member outside the edited metadata'
    else:
        project = edi.Project.load(source)
        assert _snapshot(source) == before, (
            'Loading the original path after interruption must recover the earlier project bytes'
        )
    assert project.experiments.names == ['east', 'west'], (
        'The recovered project must reopen with both authored experiments'
    )


def compete_with_writer(source, output, operation, command_fault, parked_writer):
    ready, ready_write = os.pipe()
    resume, resume_write = os.pipe()
    worker = Path(command_publication.__file__).with_name('publication_reader.py')
    args = [sys.executable, worker, operation, source, output]
    environment = {
        **os.environ,
        **command_fault,
        'EDI_COMMAND_PUBLICATION_CONTENDER_LOCK': str(project_lock_file(source)),
        'EDI_COMMAND_PUBLICATION_CONTENDER_FD': str(ready_write),
        'EDI_COMMAND_PUBLICATION_READY_FD': str(ready_write),
        'EDI_COMMAND_PUBLICATION_RESUME_FD': str(resume),
    }
    if operation == 'save':
        environment['EDI_COMMAND_PUBLICATION_PAUSE_FROM'] = str(source)
    with (
        os.fdopen(ready, 'rb') as observed,
        os.fdopen(ready_write, 'wb') as observed_child,
        os.fdopen(resume, 'rb') as resume_child,
        os.fdopen(resume_write, 'wb') as resume_save,
        subprocess.Popen(
            list(map(str, args)),
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=environment,
            pass_fds=(observed_child.fileno(), resume_child.fileno()),
        ) as contender,
    ):
        observed_child.close()
        resume_child.close()
        try:
            assert receive_token(observed.fileno(), b'r'), (
                'The competing process must be ready before starting the calc writer'
            )
            with parked_writer as (writer, release):
                assert_project_lock_held(source)
                contender.stdin.write('start\n')
                contender.stdin.flush()
                lock_requested = receive_token(observed.fileno(), b'c')
                release.close()
                _, writer_error = finish(writer)
                resume_save.close()
                out, err = finish(contender)
            assert lock_requested, (
                f'The competing {operation} must request the project lock during the move: {err}'
            )
            return writer.returncode, writer_error, contender.returncode, out, err
        finally:
            if contender.returncode is None:
                contender.kill()
                finish(contender)


@pytest.mark.parametrize('operation', ['save', 'save-as', 'reopen'])
def test_project_operations_during_calc_keep_a_complete_generation(
    tmp_path, command_fault, operation
):
    source = powder_for_both_engines(tmp_path, ('east', 'west'))
    control = invoke(calc_command('crysta', source))
    assert control.returncode == 0, 'The fixture must have a complete earlier calculation'
    for name in ('east', 'west'):
        path = source / f'experiments/{name}.edi'
        text = path.read_text()
        assert 'c0 0 5' in text, 'The fixture must start with an authored constant background'
        path.write_text(text.replace('c0 0 5', 'c0 0 11'))
    monitor = Path('analysis/beam-monitor.txt')
    monitor_bytes = b'Measured monitor counts: 28 31 27\n'
    (source / monitor).write_bytes(monitor_bytes)
    code, writer_error, status, result, reader_error = compete_with_writer(
        source,
        tmp_path / 'copy',
        operation,
        command_fault,
        park_project_writer(source, 'crysta', command_fault),
    )
    assert code == 0, f'The calc must complete beside a project operation: {writer_error}'
    if operation == 'save':
        # The calc rewrote both files after this project was opened: the save says so, keeps them.
        reason = 'another program changed experiments/east.edi, experiments/west.edi'
        assert status == 1 and reason in reader_error, (
            f'A save over files another program changed must be refused by name: {reader_error}'
        )
    else:
        assert status == 0, f'The competing read or copy must complete: {reader_error}'
    expected = [(i, x, 11) for i, x in enumerate(GRID, 1)]
    assert all(
        _series(source / f'experiments/{name}.edi') == expected for name in ('east', 'west')
    ), 'A competing operation must leave the complete published generation in its source'
    if operation == 'reopen':
        assert json.loads(result) == {name: [11] * len(GRID) for name in ('east', 'west')}, (
            'The competing reopen must see both experiments with the authored background'
        )
        return

    saved = source if operation == 'save' else tmp_path / 'copy'
    assert not list(saved.glob('.crysta-write-*')), (
        'A concurrent save must leave the completed project free of the calc recovery data'
    )
    assert (saved / monitor).is_file() and (saved / monitor).read_bytes() == monitor_bytes, (
        'A concurrent save must preserve files carried forward from the complete source'
    )
    project = edi.Project.load(saved)
    assert project.experiments.names == ['east', 'west'], (
        'A concurrent save must preserve both authored experiments'
    )
    if operation == 'save':
        assert project.name != 'Saved while calc was running', (
            'A refused save must not write its change of the project name'
        )
    for experiment in project.experiments:
        assert experiment.background_terms[0].coef.value == 11, (
            'A concurrent save must preserve the authored input used for the calculation'
        )


@pytest.mark.parametrize('operation', ['reopen', 'reopen-file', 'report'])
def test_public_operation_waits_through_folder_swap(tmp_path, command_fault, operation):
    source = powder_for_both_engines(tmp_path, ('east', 'west'))
    worker = Path(command_publication.__file__).with_name('save_worker.py')
    args = [sys.executable, worker, 'edi', 'save', source]
    output = source / 'reports/observed.cif'
    parked = park_before_move(args, source, command_fault)
    code, writer_error, status, result, reader_error = compete_with_writer(
        source, output, operation, command_fault, parked
    )
    assert code == 0 and status == 0, (
        f'Folder Save and the competing operation must complete: {writer_error}, {reader_error}'
    )
    if operation == 'report':
        assert output.is_file() and 'data_' in output.read_text(), (
            'The report must publish inside the complete replacement project'
        )
    else:
        assert json.loads(result) == {name: [5] * len(GRID) for name in ('east', 'west')}, (
            'Loading after the swap must see every authored experiment in the replacement folder'
        )


def test_engine_nested_fit_report_uses_the_project_lock(tmp_path, command_fault):
    source = fit_source(tmp_path / 'source', 'lif-xray-s1')
    reports = source / 'reports'
    reports.mkdir(exist_ok=True)
    output = reports / 'fitted.json'
    args = [engine_cli(), 'fit', source, '--dry', '--out', output, '--verbosity', 'compact']
    with park_before_move(args, output, command_fault) as (writer, release):
        assert_project_lock_held(source)
        release.close()
        stdout, stderr = finish(writer)
    assert writer.returncode == 0 and machine_records(stdout) == ['fit'], (
        f'The native fit must finish a real nested report publication: {stderr}'
    )
    assert json.loads(output.read_text())['parameters'], (
        'A completed fit report must contain its parameter records'
    )


@pytest.mark.parametrize('grouped', [False, True], ids=['separate-documents', 'grouped-document'])
def test_reopen_after_interrupted_link_materialisation(tmp_path, command_fault, grouped):
    source = powder_for_both_engines(tmp_path, ('east', 'west'))
    folder = source / 'experiments'
    external = tmp_path / 'linked'
    if grouped:
        east, west = folder / 'east.edi', folder / 'west.edi'
        east.write_bytes(east.read_bytes() + b'\n' + west.read_bytes())
        west.unlink()
    folder.rename(external)
    _symlink(external, folder)
    before = _snapshot(external)
    with park_project_writer(source, 'crysta', command_fault, linked=True) as (process, _):
        process.kill()
        finish(process)
    try:
        project = edi.Project.load(source)
    except (OSError, RuntimeError, ValueError) as error:
        pytest.fail(f'Reopening after interruption must recover the linked project: {error}')
    expected_names = ['east'] if grouped else ['east', 'west']
    assert project.experiments.names == expected_names, (
        'Reopening after interruption must recover the original experiment roster'
    )
    assert _snapshot(external) == before and {
        path.name: path.read_bytes() for path in folder.glob('*.edi')
    } == {name.name: body for name, body in before.items()}, (
        'Recovery must restore the complete original input without modifying the linked source'
    )


def serialized_measurement_link(tmp_path, source, *, comment):
    initial_file = tmp_path / 'measurements' / 'east.xye'
    _link_measurements(source, initial_file)
    measurements = tmp_path / 'Beam measurements'
    initial_file.parent.rename(measurements)
    linked = measurements / initial_file.name
    member = source / BANK
    old_link = '../measurements/east.xye'
    member.write_text(member.read_text().replace(old_link, "'../Beam measurements/east.xye'"))
    saved = tmp_path / 'saved'
    edi.Project.load(source).save_as(saved)
    member = saved / BANK
    text = member.read_text()
    line = next(line for line in text.splitlines() if line.startswith('_data_source.path '))
    assert (saved / shlex.split(line)[1]).resolve() == linked.resolve(), (
        'A normally saved quoted path must resolve to the actual linked observation file'
    )
    if comment:
        member.write_text(text.replace(line + '\n', line + ' # authored observation\n'))
    assert tuple(edi.Project.load(saved).experiments['east'].data.axis()) == GRID, (
        'The loader must resolve the quoted path with the actual linked grid before calc'
    )
    return saved, linked


@pytest.mark.parametrize(
    ('dependency', 'driver'),
    [
        *(
            pytest.param(dep, driver, id=f'{dep}-{driver}')
            for dep in ('external-grid', 'structure', 'quoted-grid')
            for driver in ('edi', 'crysta')
        ),
        pytest.param('quoted-grid-comment', 'edi', id='quoted-grid-comment-edi'),
    ],
)
def test_calc_rechecks_inputs_before_publication(tmp_path, command_fault, driver, dependency):
    source = powder_for_both_engines(tmp_path, ('east',))
    changed_grid = tuple(value + 200 for value in GRID)
    expected_source = _snapshot(source)
    if dependency != 'structure':
        if dependency.startswith('quoted-grid'):
            source, changed_input = serialized_measurement_link(
                tmp_path, source, comment=dependency.endswith('comment')
            )
        else:
            changed_input = tmp_path / 'measurements' / 'east.xye'
            _link_measurements(source, changed_input)
        expected_source = _snapshot(source)
        after = ''.join(f'{x} {y} 1\n' for x, y in zip(changed_grid, OBSERVED, strict=True))
    else:
        changed_input = source / CELL
        after = '# The structure was removed from this project after calculation.\n'
        expected_source[CELL.parent][Path(CELL.name)] = after.encode()
    revision = tmp_path / 'new-input'
    revision.write_text(after)
    if dependency == 'external-grid':
        # A same-size edit can retain its timestamp on a coarse-grained filesystem.
        original = changed_input.stat()
        os.utime(revision, ns=(original.st_atime_ns, original.st_mtime_ns))
    elif dependency.startswith('quoted-grid'):
        original = changed_input.stat()
        os.utime(revision, ns=(original.st_atime_ns, original.st_mtime_ns + 2_000_000_000))
    receipt = tmp_path / 'receipt'
    result = invoke(
        calc_command(driver, source),
        **command_fault,
        EDI_COMMAND_PUBLICATION_CONTENDER_LOCK=str(project_lock_file(source)),
        EDI_COMMAND_PUBLICATION_EDIT_INPUT=str(changed_input),
        EDI_COMMAND_PUBLICATION_INPUT_REVISION=str(revision),
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
    )
    assert receipt.is_file() and receipt.read_text() == 'input replaced at publication lock\n', (
        f'The input must change at the native project publication lock: {result.stderr}'
    )
    assert changed_input.read_text() == after, 'Calc must leave the later authored input intact'
    if result.returncode:
        assert machine_records(result.stdout) == ['error'], (
            'Refusing a changed input must report one terminal failure'
        )
        assert _snapshot(source) == expected_source, (
            'A calc refusing a changed input must keep the authored edit and publish no series'
        )
    else:
        assert dependency != 'structure', (
            'Calc must refuse publication when the structure it calculated is no longer available'
        )
        expected = [(i, x, 5) for i, x in enumerate(changed_grid, 1)]
        assert _series(source / BANK) == expected, (
            'A successful calc must publish series on the grid of the current linked measurement'
        )


def test_fresh_calc_copy_carries_the_input_generation_used_for_output(tmp_path, command_fault):
    source = powder_for_both_engines(tmp_path, ('east',))
    measurements = tmp_path / 'measurements/east.xye'
    _link_measurements(source, measurements)
    output = tmp_path / 'copy'
    changed = tuple(value + 200 for value in GRID)
    revision = tmp_path / 'new-input'
    revision.write_text(''.join(f'{x} {y} 1\n' for x, y in zip(changed, OBSERVED, strict=True)))
    stamp = measurements.stat()
    os.utime(revision, ns=(stamp.st_atime_ns, stamp.st_mtime_ns + 2_000_000_000))
    receipt = tmp_path / 'receipt'
    before = _snapshot(source)
    result = invoke(
        [*python_calc(source), '--output', output],
        **command_fault,
        EDI_COMMAND_PUBLICATION_CONTENDER_LOCK=str(project_lock_file(source)),
        EDI_COMMAND_PUBLICATION_EDIT_AT_LOCK='3',
        EDI_COMMAND_PUBLICATION_EDIT_INPUT=str(measurements),
        EDI_COMMAND_PUBLICATION_INPUT_REVISION=str(revision),
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
    )
    assert receipt.is_file() and receipt.read_text() == 'input replaced at publication lock\n', (
        f'The dependency must change as the fresh copy requests its source lock: {result.stderr}'
    )
    assert _snapshot(source) == before and not revision.exists(), (
        'The fresh calc must leave the later linked edit and its source project intact'
    )
    if result.returncode:
        assert machine_records(result.stdout) == ['error'] and not output.exists(), (
            'A refused fresh calc must leave no output and report one terminal error'
        )
    else:
        grid = tuple(edi.Project.load(output).experiments['east'].data.axis())
        assert grid in {GRID, changed} and _series(output / BANK) == [
            (index, point, 5) for index, point in enumerate(grid, 1)
        ], 'The fresh output must carry the same linked grid it used for its published series'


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
        script = 'import edi, sys; edi.Project.load(sys.argv[1]).save()'
        command = [sys.executable, '-c', script, archive]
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
def test_archive_save_as_preserves_a_rival_that_arrives_after_preflight(
    tmp_path, command_fault, suffix
):
    source = _powder(tmp_path / 'source', background='7')
    rival_source = _powder(tmp_path / 'rival-source', background='23')
    archive = tmp_path / f'shared.{suffix}'
    rival = tmp_path / f'rival.{suffix}'
    edi.Project.load(rival_source).save_as(rival)
    rival_bytes = rival.read_bytes()
    pending = archive.with_name(archive.name + '.edi-staged')
    pending_bytes = b'Another session is still writing its draft\n'
    pending.write_bytes(pending_bytes)
    receipt = tmp_path / 'moves'
    command = 'import edi, sys; edi.Project.load(sys.argv[1]).save_as(sys.argv[2])'

    assert not archive.exists(), 'Save As starts with an unused destination name'
    result = invoke(
        [sys.executable, '-c', command, source, archive],
        **command_fault,
        EDI_COMMAND_PUBLICATION_CONTENDER_LOCK=str(project_lock_file(archive)),
        EDI_COMMAND_PUBLICATION_EDIT_AT_LOCK='1',
        EDI_COMMAND_PUBLICATION_EDIT_INPUT=str(archive),
        EDI_COMMAND_PUBLICATION_INPUT_REVISION=str(rival),
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
    )

    assert receipt.is_file() and receipt.read_text() == 'input replaced at publication lock\n', (
        'The rival archive must arrive at the publication lock after the initial name check'
    )
    assert result.returncode != 0 and 'choose a new name' in result.stderr, (
        'Save As must refuse the name that the rival occupied'
    )
    assert archive.read_bytes() == rival_bytes, (
        'A refused Save As must retain the competing archive byte for byte'
    )
    assert pending.read_bytes() == pending_bytes, (
        'A refused Save As must preserve the earlier draft'
    )


def prepare_interrupted_results(analysis):
    # The prepared result-set journal is the on-disk recovery contract of crysta's fit of a series.
    older = {
        'scan-notes.csv': b'point,note\n1,Earlier complete generation\n',
        'results-provenance.csv': b'point,source\n1,original-observation.edi\n',
    }
    aside = analysis / '.publish-old'
    aside.mkdir()
    for name, body in older.items():
        (aside / name).write_bytes(body)
    (analysis / 'scan-notes.csv').write_bytes(b'point,note\n1,Uncommitted generation\n')
    journal_lines = [
        'prepared',
        *(f'old {name}' for name in older),
        *(f'new {name}' for name in older),
    ]
    (analysis / '.publishing').write_bytes(('\n'.join(journal_lines) + '\n').encode())
    return older


@pytest.mark.parametrize('driver', ['edi', 'crysta'])
@pytest.mark.parametrize('linked', [False, True], ids=['ordinary', 'linked-analysis'])
def test_load_refuses_unsettled_results_and_recovers_on_retry(
    tmp_path, command_fault, driver, linked
):
    source = powder_for_both_engines(tmp_path, ('east',))
    analysis = source / 'analysis'
    if linked:
        external = analysis.rename(tmp_path / 'shared-analysis')
        _symlink(external, analysis)
    earlier = prepare_interrupted_results(analysis)
    retained = analysis / '.publish-old/scan-notes.csv'
    receipt = tmp_path / 'receipt'
    args = [*calc_command(driver, source), '--dry']
    denied = invoke(
        args,
        **command_fault,
        EDI_COMMAND_PUBLICATION_REFUSE_RECOVERY_FROM=str(retained),
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
    )
    assert receipt.is_file() and receipt.read_text() == 'result restoration refused\n', (
        'The ordinary read must reach the native restoration of an interrupted results publication'
    )
    assert retained.is_file() and retained.read_bytes() == earlier['scan-notes.csv'], (
        'Refused restoration must retain the earlier result needed for a retry'
    )
    retry = invoke(args)
    assert retry.returncode == 0, (
        f'The next ordinary read must recover the results: {retry.stderr}'
    )
    assert all((analysis / name).read_bytes() == body for name, body in earlier.items()), (
        'Retrying recovery must restore every member of the earlier result generation'
    )
    assert (not linked or analysis.is_symlink()) and not (analysis / '.publishing').exists(), (
        'Successful recovery must settle the journal and preserve the linked analysis layout'
    )
    assert denied.returncode != 0 and machine_records(denied.stdout) != ['calc'], (
        'An ordinary read must refuse while a result generation cannot be settled'
    )


@pytest.mark.parametrize('suffix', ['zip', 'h5'])
def test_direct_archive_export_settles_interrupted_results(tmp_path, suffix):
    source = powder_for_both_engines(tmp_path, ('east',))
    project = edi.Project.load(source)
    earlier = prepare_interrupted_results(source / 'analysis')
    archive = tmp_path / f'results.{suffix}'
    project.export_zip(archive)
    members = {f'analysis/{name}' for name in earlier}
    inspected = archive
    if suffix == 'h5':
        # Inspect the project unpacked by the supported reader without re-saving its model.
        inspected = tmp_path / 'reopened.zip'
        edi.Project.load(archive).export_zip(inspected)
    with zipfile.ZipFile(inspected) as project_zip:
        actual = {
            name: project_zip.read(name) for name in members.intersection(project_zip.namelist())
        }
    assert actual == {f'analysis/{name}': body for name, body in earlier.items()}, (
        'A direct archive must contain the complete earlier result generation after recovery'
    )
    assert not (source / 'analysis/.publishing').exists(), (
        'Export must settle the source results before packing the project'
    )


@pytest.mark.parametrize('suffix', ['zip', 'h5'])
def test_overlapping_archive_saves_use_private_drafts(tmp_path, command_fault, suffix):
    source = _powder(tmp_path / 'first', background='7')
    archive = tmp_path / f'shared.{suffix}'
    edi.Project.load(source).save_as(archive)
    save = (
        'import edi, sys; project = edi.Project.load(sys.argv[1]); '
        "project.experiments['east'].background_terms[0].coef.value = float(sys.argv[2]); "
        'project.save()'
    )
    receipts = [tmp_path / f'moves-{index}' for index in range(2)]
    overlap_at_move(
        [sys.executable, '-c', save, archive, '11'],
        [sys.executable, '-c', save, archive, '23'],
        archive,
        command_fault,
        receipts,
    )
    first_drafts, second_drafts = [draft_paths(receipt, {archive}) for receipt in receipts]
    assert first_drafts.isdisjoint(second_drafts), (
        'Both ordinary Saves must publish complete files from separate private drafts'
    )
    project = edi.Project.load(archive)
    assert project.experiments['east'].background_terms[0].coef.value in {11, 23}, (
        'A reopened archive must contain a complete model saved by one of the writers'
    )
