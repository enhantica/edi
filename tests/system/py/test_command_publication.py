"""Public results and recovery are reported after the filesystem decides ownership."""

import csv
import errno
import re
import shutil
import signal
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from threading import Barrier, Event

import edi
import pytest
from edi import __main__ as cli

from conftest import corpus_case_dir
from tests.system.py import test_calc_output_snapshot
from tests.system.py.test_calc_output_snapshot import (
    _powder,  # noqa: PLC2701
    _snapshot,  # noqa: PLC2701
)
from tests.test_magnetic_child_reflections import _write  # noqa: PLC2701

SCAN_ROWS = ('results.csv', 'results-provenance.csv')
publication_move = test_calc_output_snapshot.interpose_output_move


def fit_source(root, case='lif-xray-s1', mode=None):
    shutil.copytree(corpus_case_dir(case) / 'project', root)
    analysis = root / 'analysis/analysis.edi'
    text = re.sub(
        r'^_minimizer\.max_iterations .*\n', '', analysis.read_text(), flags=re.MULTILINE
    )
    if mode is not None:
        text = text.replace('_fitting_mode.type sequential', f'_fitting_mode.type {mode}')
    analysis.write_text(text + '\n_minimizer.max_iterations 1\n')
    return root


def magnetic_command(root):
    source = _write(root, 'nio')
    model = edi.Project.load(source)
    graph = edi.magnetic_candidate_graph(model, 'nio', '0,0,0')
    node = next(index for index, row in enumerate(graph.nodes) if row['level'] == 1 and row['bns'])
    return ['magnetic', 'add', str(source), '--parent', 'nio', '--k', '0,0,0', '--node', str(node)]


def machine_records(output):
    return [
        line.removeprefix('record=') for line in output.splitlines() if line.startswith('record=')
    ]


@pytest.mark.parametrize(
    ('command', 'report', 'extra'),
    [
        pytest.param('calc', 'machine', (), id='calc-machine'),
        pytest.param('calc', 'human', (), id='calc-human'),
        pytest.param('fit', 'machine', (), id='fit-machine'),
        pytest.param('fit', 'machine', ('--stream',), id='fit-streamed'),
        pytest.param('fit', 'human', (), id='fit-human'),
    ],
)
@pytest.mark.parametrize('fault', ['collision', 'permission', 'clear'])
def test_report_waits_for_publication(
    tmp_path, capsys, publication_move, command, report, extra, fault
):
    source = fit_source(tmp_path / 'source') if command == 'fit' else _powder(tmp_path / 'source')
    output = tmp_path / 'output'
    before = _snapshot(source)
    observed = []

    def obstruct(destination):
        if destination != output or observed:
            return
        observed.append(capsys.readouterr())
        if fault == 'permission':
            raise PermissionError(errno.EACCES, 'test publication refused', str(output))
        if fault == 'collision':
            output.mkdir()
            (output / 'other.txt').write_bytes(b'Another run owns these bytes\n')

    publication_move(obstruct)
    args = [command, str(source), '--report', report, *extra, '--output', str(output)]
    try:
        code = cli.main(args)
    except PermissionError as exc:
        pytest.fail(f'{command} leaked the filesystem refusal instead of reporting it: {exc}')
    after = capsys.readouterr()
    assert len(observed) == 1, 'The fault must reach the actual public destination move'
    during = observed[0]
    assert _snapshot(source) == before, 'Publication must preserve the inputs byte for byte'
    if fault == 'clear':
        assert code == 0 and edi.Project.load(output).experiments, (
            'A successful publication must leave a reopenable project'
        )
    else:
        assert code != 0 and str(output) in after.err, (
            'The command must name the refused public path'
        )
    if fault == 'collision':
        assert _snapshot(output) == {Path('other.txt'): b'Another run owns these bytes\n'}, (
            'Publication must preserve the contender and its entire output tree'
        )
    elif fault == 'permission':
        assert not output.exists(), 'Permission refusal must leave the public destination absent'
    if report == 'machine':
        before_records = machine_records(during.out)
        assert all(record == 'progress' for record in before_records), (
            'Only progress records may precede the publication decision'
        )
        if extra:
            assert before_records, 'Streaming a real fit must still emit live progress'
        terminal = command if fault == 'clear' else 'error'
        assert machine_records(after.out) == [terminal], (
            'The command must report exactly one terminal record for its publication outcome'
        )
        if fault != 'clear':
            assert 'status=error' in after.out, 'A refused publication must report error status'
    else:
        assert '  done · ' not in during.out, 'The human fit completion must follow publication'
        if command == 'fit':
            assert ('  done · ' in after.out) == (fault == 'clear'), (
                'The human fit completion line must reflect the publication outcome'
            )


@pytest.mark.parametrize('extra', [(), ('--stream',)], ids=['buffered', 'streamed'])
def test_terminal_fit_waits_for_final_project_save(tmp_path, monkeypatch, capsys, extra):
    source = fit_source(tmp_path / 'source')
    output = tmp_path / 'output'
    before = _snapshot(source)
    observed = []

    def refuse_final_save(project):
        observed.append((Path(project.location), capsys.readouterr().out))
        raise ValueError('test final project save refused')

    monkeypatch.setattr(edi.Project, '_save_silent', refuse_final_save)
    code = cli.main(['fit', str(source), '--report', 'machine', *extra, '--output', str(output)])
    after = capsys.readouterr()
    assert len(observed) == 1 and observed[0][0] != output, (
        'The fault must reach the fitted project save while the project stays private'
    )
    assert code != 0 and 'test final project save refused' in after.err, (
        'A refused final save must be visible to the caller'
    )
    assert _snapshot(source) == before, 'A refused final save must preserve the original project'
    assert all(record == 'progress' for record in machine_records(observed[0][1])), (
        'A fit may only stream progress before its final save succeeds'
    )
    assert machine_records(after.out) == ['error'], 'A refused final save has one terminal error'


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('report', ['human', 'machine'])
def test_cancelled_scan_keeps_committed_rows_at_its_reported_recovery_path(
    tmp_path, monkeypatch, capsys, mode, report
):
    source = fit_source(tmp_path / 'source', 'cosio-d20-scan-3f', mode)
    output = tmp_path / 'output'
    other = _powder(tmp_path / 'other', cell='3.7', background='23')
    source_before, other_before = _snapshot(source), _snapshot(other)
    observed = {}
    fit = edi.Analysis.fit

    def cancel_after_first_row(analysis, **kwargs):
        original = kwargs.get('on_file_complete')

        def completed(row):
            if original:
                original(row)
            if not observed:
                (stage,) = tmp_path.rglob('analysis/results.csv')
                observed.update({
                    name: (stage.parent / name).read_bytes()
                    for name in SCAN_ROWS
                    if (stage.parent / name).is_file()
                })
                other.rename(output)
                signal.raise_signal(signal.SIGINT)

        return fit(analysis, **(kwargs | {'on_file_complete': completed}))

    with monkeypatch.context() as seam:
        seam.setattr(edi.Analysis, 'fit', cancel_after_first_row)
        code = cli.main(['fit', str(source), '--output', str(output), '--report', report])
    capture = capsys.readouterr()
    diagnostic = capture.out + capture.err
    assert code != 0 and 'results.csv' in observed, (
        'The collision must interrupt an actual scan after the engine commits its first row'
    )
    assert len(list(csv.DictReader(observed['results.csv'].decode().splitlines()))) == 1, (
        'The recovery oracle must contain a real committed row before cancellation'
    )
    assert (_snapshot(source), _snapshot(output)) == (source_before, other_before), (
        'The source and the competing project must retain all their bytes'
    )
    defects = []
    if re.search(rf'\bfit\s+["\']?{re.escape(str(output))}(?=["\'\s]|$)', diagnostic):
        defects.append('the resume command names the competing project')
    recoveries = [
        path.parent.parent
        for path in tmp_path.rglob('analysis/results.csv')
        if all(
            (path.parent / name).is_file() and (path.parent / name).read_bytes() == data
            for name, data in observed.items()
        )
    ]
    if len(recoveries) != 1:
        defects.append('the committed results and provenance have no surviving recovery project')
    elif str(recoveries[0]) not in diagnostic:
        defects.append('the error does not tell the user where to resume')
    if report == 'machine' and machine_records(capture.out) != ['error']:
        defects.append('the machine stream does not contain exactly one terminal error')
    assert not defects, (
        'A refused scan publication must preserve actionable recovery: ' + '; '.join(defects)
    )
    recovered = recoveries[0]
    assert cli.main(['fit', str(recovered), '--report', 'machine']) == 0, (
        'The reported recovery project must be resumable through the normal command'
    )
    for name, prefix in observed.items():
        assert (recovered / 'analysis' / name).read_bytes().startswith(prefix), (
            'Resumption must retain the exact prefix of already committed rows'
        )
    rows = (recovered / 'analysis/results.csv').read_text().splitlines()
    assert len(list(csv.DictReader(rows))) == 3, (
        'Resumption must finish each of the three authored members exactly once'
    )


@pytest.mark.parametrize('first', ['fit', 'scan', 'calc', 'magnetic'])
def test_distinct_outputs_can_share_a_new_parent(tmp_path, monkeypatch, first):
    parent = tmp_path / 'results'
    other_source = _powder(tmp_path / 'other', cell='3.7')
    source = tmp_path / 'source'
    if first == 'magnetic':
        args = magnetic_command(source)
    elif first == 'calc':
        args = ['calc', str(_powder(source))]
    else:
        case = 'cosio-d20-scan-3f' if first == 'scan' else 'lif-xray-s1'
        args = ['fit', str(fit_source(source, case))]
    sources = (_snapshot(source), _snapshot(other_source))
    ready = Barrier(2, timeout=5)
    mkdir = Path.mkdir
    crossings = []

    def concurrent_mkdir(path, *args, **kwargs):
        if path == parent:
            crossings.append(path.exists())
            ready.wait()
        return mkdir(path, *args, **kwargs)

    monkeypatch.setattr(Path, 'mkdir', concurrent_mkdir)
    with ThreadPoolExecutor(max_workers=1) as worker:
        other = worker.submit(cli.main, ['calc', str(other_source), '--output', str(parent / 'b')])
        try:
            code = cli.main([*args, '--output', str(parent / 'a')])
            other_code = other.result()
        except FileExistsError as exc:
            pytest.fail(f'Distinct runs failed while creating their shared parent: {exc}')
    assert crossings == [False, False], 'Both runs must attempt to create the same absent parent'
    assert (code, other_code) == (0, 0), 'Both operations must publish to their distinct leaves'
    assert {path.name for path in parent.iterdir()} == {'a', 'b'}, (
        'The shared parent must contain only the two complete output leaves'
    )
    assert (
        edi.Project.load(parent / 'a').experiments and edi.Project.load(parent / 'b').experiments
    ), 'Each leaf must contain a reopenable project'
    assert (_snapshot(source), _snapshot(other_source)) == sources, (
        'Concurrent runs must never modify their input projects'
    )


@pytest.mark.parametrize('first', ['fit', 'calc', 'magnetic'])
def test_failed_run_keeps_a_parent_already_observed_by_another_run(
    tmp_path, monkeypatch, capsys, first
):
    parent = tmp_path / 'results'
    other_source = _powder(tmp_path / 'other')
    source = tmp_path / 'source'
    if first == 'magnetic':
        args = magnetic_command(source)
    elif first == 'fit':
        args = ['fit', str(fit_source(source))]
    else:
        args = ['calc', str(_powder(source))]
    watched = Event()
    release = Event()
    stage = cli._private_folder
    save = edi.Project._save_as_silent
    attempted = []

    def hold_after_parent_check(destination, *args, **kwargs):
        if Path(destination) == parent / 'other':
            watched.set()
            assert release.wait(5), 'The refused writer must release the other operation'
        return stage(destination, *args, **kwargs)

    def refuse_initial_save(project, destination):
        if not attempted:
            attempted.append(Path(destination))
            assert parent.is_dir(), 'The first writer must create the shared results parent'
            pending.append(
                worker.submit(
                    cli.main, ['calc', str(other_source), '--output', str(parent / 'other')]
                )
            )
            assert watched.wait(5), 'The other writer must finish its parent check before refusal'
            raise ValueError('test first save refused')
        return save(project, destination)

    monkeypatch.setattr(cli, '_private_folder', hold_after_parent_check)
    monkeypatch.setattr(edi.Project, '_save_as_silent', refuse_initial_save)
    pending = []
    with ThreadPoolExecutor(max_workers=1) as worker:
        try:
            code = cli.main([*args, '--output', str(parent / 'refused')])
        finally:
            release.set()
        try:
            other_code = pending[0].result()
        except FileNotFoundError as exc:
            pytest.fail(f'Failed-run cleanup removed the shared parent: {exc}')
    assert attempted and watched.is_set(), (
        'The witness must reach both writers and the shared parent'
    )
    assert code != 0 and 'test first save refused' in capsys.readouterr().err, (
        'The first writer must preserve its original refusal diagnostic'
    )
    assert other_code == 0 and edi.Project.load(parent / 'other').experiments, (
        'The second writer must complete its independent output after the first writer refuses'
    )
    assert not (parent / 'refused').exists(), 'The refused run must not publish a partial project'


@pytest.mark.parametrize('suffix', ['', '.zip', '.h5'], ids=['folder', 'zip', 'nexus'])
def test_magnetic_add_preserves_a_project_arriving_before_save(
    tmp_path, monkeypatch, capsys, suffix
):
    arguments = magnetic_command(tmp_path / 'source')
    output = tmp_path / f'result{suffix}'
    competitor = _powder(tmp_path / 'competitor', cell='3.7', background='23')
    if suffix:
        archive = tmp_path / f'competitor{suffix}'
        edi.Project.load(competitor).save_as(archive)
        competitor = archive
    before = _snapshot(competitor)
    before_source = _snapshot(tmp_path / 'source')
    add = edi.add_magnetic_candidates
    arrived = []

    def add_then_publish(*args, **kwargs):
        result = add(*args, **kwargs)
        assert result['added'] and not output.exists(), (
            'Real magnetic candidates must be prepared while the destination is absent'
        )
        competitor.rename(output)
        arrived.append(output)
        return result

    monkeypatch.setattr(edi, 'add_magnetic_candidates', add_then_publish)
    code = cli.main([*arguments, '--output', str(output)])
    capture = capsys.readouterr()
    assert arrived == [output], 'The competing project must arrive after magnetic preflight'
    assert _snapshot(output) == before, (
        'A fresh magnetic output must preserve every competitor byte'
    )
    assert code != 0 and str(output) in capture.err and not capture.out.startswith('Added '), (
        'Magnetic add must report a refusal and omit success when publication cannot finish'
    )
    assert _snapshot(tmp_path / 'source') == before_source, (
        'A refused magnetic publication must leave the original project intact'
    )


def test_in_place_calc_does_not_leave_one_updated_experiment(tmp_path, publication_move, capsys):
    source = _powder(tmp_path / 'source', banks=('east', 'west'))
    control = shutil.copytree(source, tmp_path / 'control')
    before = _snapshot(source)
    args = ['calc', str(source), '--report', 'machine']
    assert cli.main(['calc', str(control)]) == 0 and all(
        b'_data_calc.' in path.read_bytes() for path in (control / 'experiments').glob('*.edi')
    ), 'The control must write the calculated data to both independent experiment documents'
    capsys.readouterr()
    refused = []

    def refuse_second_experiment(destination):
        if destination.name == 'west.edi' and not refused:
            refused.append(destination)
            raise PermissionError(errno.EACCES, 'test second experiment refused', str(destination))

    publication_move(refuse_second_experiment)
    try:
        code = cli.main(args)
    except PermissionError:
        code = None
    capture = capsys.readouterr()
    assert refused, 'The fault must reach the second experiment replacement'
    assert _snapshot(source) == before, (
        'Refused in-place calc must leave both documents byte intact'
    )
    assert code not in {0, None} and machine_records(capture.out) == ['error'], (
        'Refused in-place calc must return failure with one terminal machine error'
    )
