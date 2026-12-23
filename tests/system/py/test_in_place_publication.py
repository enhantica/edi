"""Public project writes preserve the inputs and every competing writer's files."""

import csv
import errno
import re
import shutil
import signal
import sys
from pathlib import Path

import edi
import gemmi
import pytest
from edi import __main__ as cli

from tests.conftest import crysta_reference_prefix
from tests.fixtures.project_output import command_publication
from tests.fixtures.project_output.command_publication import (
    invoke,
    python_calc,
    refuse_second_calc_document,
)
from tests.fixtures.read_access import deny_windows_replacement
from tests.fixtures.surface_roughness.project import specimen, standalone_command
from tests.system.py.test_calc_output_snapshot import (
    BANK,
    CELL,
    GRID,
    OBSERVED,
    _cell_a,  # noqa: PLC2701
    _link_measurements,  # noqa: PLC2701
    _powder,  # noqa: PLC2701
    _series,  # noqa: PLC2701
    _snapshot,  # noqa: PLC2701
    _symlink,  # noqa: PLC2701
)
from tests.system.py.test_command_publication import (
    SCAN_ROWS,
    fit_source,
    machine_records,
    magnetic_command,
)

command_fault = command_publication.command_fault
PUBLICATION_ERROR = 'test publication refused'


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('output_copy', [False, True], ids=['in-place', 'output-copy'])
def test_cancel_before_first_descent_of_repeat_scan(
    tmp_path, monkeypatch, capsys, mode, output_copy
):
    source = fit_source(tmp_path / 'source', 'cosio-d20-scan-3f', mode)
    args = ['fit', str(source), '--report', 'machine']
    assert cli.main(args) == 0, 'A complete pass must precede the repeat scan'
    capsys.readouterr()
    before = _snapshot(source)
    analysis = source / 'analysis'
    retained = {
        name: (analysis / name).read_bytes() for name in SCAN_ROWS if (analysis / name).is_file()
    }
    assert 'results.csv' in retained, 'The first pass must commit its result rows'
    fit = edi.Analysis.fit
    seen = []

    def cancel_at_start(analysis, **kwargs):
        original = kwargs.get('on_scan_start')

        def started(event):
            if original:
                original(event)
            seen.append(event)
            signal.raise_signal(signal.SIGINT)

        return fit(analysis, **(kwargs | {'on_scan_start': started}))

    monkeypatch.setattr(edi.Analysis, 'fit', cancel_at_start)
    target = tmp_path / 'result' if output_copy else source
    if output_copy:
        args += ['--output', str(target)]
    code = cli.main(args)
    report = capsys.readouterr()
    assert len(seen) == 1, 'The repeat scan must reach its real start callback'
    assert _snapshot(source) == before, 'Early cancellation must keep the original model and rows'
    assert all(
        (target / 'analysis' / name).read_bytes() == value for name, value in retained.items()
    ), 'A cancelled repeat scan must retain the complete previous pass'
    assert code == 130 and machine_records(report.out) == ['fit'], (
        'Cancellation before the first descent must return the cancellation exit and a fit record'
    )
    assert 'status=cancelled' in report.out and 'resume' in (report.out + report.err).lower(), (
        'The repeat scan must identify cancellation and tell the operator how to resume'
    )


def test_calc_filesystem_refusal_names_calc(tmp_path, monkeypatch, capsys):
    source = _powder(tmp_path / 'source')
    before = _snapshot(source)

    def reject_write(*_args, **_kwargs):
        raise PermissionError(errno.EACCES, PUBLICATION_ERROR)

    monkeypatch.setattr(cli._output, 'write_project_files', reject_write)
    assert cli.main(['calc', str(source), '--report', 'machine']) != 0, (
        'A filesystem refusal must return a failed calc command'
    )
    output = capsys.readouterr()
    assert machine_records(output.out) == ['error'] and _snapshot(source) == before, (
        'A refused calc must report one terminal error and preserve the source'
    )
    assert re.search(rf'^edi calc: .*{PUBLICATION_ERROR}', output.err, re.MULTILINE), (
        'A calc filesystem refusal must name the actual command and preserve its cause'
    )


@pytest.mark.parametrize('writer', ['calc', 'fit', 'scan', 'magnetic'])
def test_output_retries_when_a_nested_parent_disappears(tmp_path, monkeypatch, writer):
    source = tmp_path / 'source'
    outer = tmp_path / 'results'
    inner = outer / 'day'
    destination = inner / 'output'
    outer.mkdir()
    if writer == 'magnetic':
        args = magnetic_command(source)
    elif writer == 'calc':
        args = ['calc', str(_powder(source))]
    else:
        case = 'cosio-d20-scan-3f' if writer == 'scan' else 'lif-xray-s1'
        args = ['fit', str(fit_source(source, case))]
    before = _snapshot(source)
    mkdir = Path.mkdir
    raced = []

    def remove_predecessors_parent(path, *args, **kwargs):
        if path == inner and not raced:
            outer.rmdir()
            raced.append(path)
        return mkdir(path, *args, **kwargs)

    monkeypatch.setattr(Path, 'mkdir', remove_predecessors_parent)
    code = cli.main([*args, '--output', str(destination)])
    assert raced == [inner], (
        'The previous command must remove its empty parent during the nested parent walk'
    )
    assert code == 0 and edi.Project.load(destination).experiments, (
        'The new writer must recreate the missing parents and publish a complete project'
    )
    assert _snapshot(source) == before and list(inner.iterdir()) == [destination], (
        'Successful output must preserve the source and leave only its complete public project'
    )


@pytest.mark.parametrize('linked', ['experiments', 'structures'])
def test_calc_copy_keeps_the_inputs_used_for_its_series(tmp_path, monkeypatch, capsys, linked):
    source = _powder(tmp_path / 'source', cell='3.1', background='7')
    destination = tmp_path / 'output'
    shared = source / linked
    shared.rename(tmp_path / linked)
    _symlink(tmp_path / linked, shared)
    relative = BANK if linked == 'experiments' else CELL
    field, original, later = (
        ('c0 0 ', '7', '23') if linked == 'experiments' else ('_cell.length_a ', '3.1', '5.002')
    )
    load = edi.Project.load
    mutations = []

    def edit_after_load(path):
        project = load(path)
        if Path(path) == source and not mutations:
            member = source / relative
            prior = member.read_text()
            changed = prior.replace(f'{field}{original}', f'{field}{later}')
            assert changed != prior, 'The fixture must exercise a real linked input change'
            member.write_text(changed)
            mutations.append(changed)
        return project

    monkeypatch.setattr(edi.Project, 'load', edit_after_load)
    code = cli.main(['calc', str(source), '--output', str(destination), '--report', 'machine'])
    report = capsys.readouterr()
    assert mutations == [(source / relative).read_text()] and shared.is_symlink(), (
        'The source must retain the later edit and its linked input directory'
    )
    if code != 0:
        assert not destination.exists() and machine_records(report.out) == ['error'], (
            'A calc that detects a changed input must refuse without publishing its copy'
        )
        assert 'changed' in report.err and str(source) in report.err, (
            'The refusal must explain which source changed during calculation'
        )
    else:
        background = load(destination).experiments['east'].background_terms[0].coef.value
        assert _cell_a(destination) == 3.1 and background == 7, (
            'A successful copy must save the same cell and background that its calculation read'
        )
        assert _series(destination / BANK) == [(i, x, 7) for i, x in enumerate(GRID, 1)], (
            'The copied calculated series must equal the authored constant background'
        )


@pytest.mark.parametrize('linked', [False, True], ids=['ordinary', 'linked'])
def test_refused_python_calc_preserves_the_whole_project(tmp_path, command_fault, linked):
    source = _powder(tmp_path / 'source', banks=('east', 'west'))
    control = shutil.copytree(source, tmp_path / 'control')
    external = tmp_path / 'shared'
    if linked:
        (source / 'experiments').rename(external)
        _symlink(external, source / 'experiments')
    predecessor = source / ('.east.edi.tmp' if linked else 'experiments/east.edi.tmp')
    predecessor.write_bytes(b'Another calculation still owns this draft\n')
    backup = (external if linked else source / 'experiments') / 'east.edi.old'
    backup.write_bytes(b'Another calculation still owns this recovery copy\n')
    before, external_before = _snapshot(source), _snapshot(external)
    result = invoke(python_calc(control))
    assert result.returncode == 0 and all(
        _series(control / f'experiments/{name}.edi') == [(i, x, 5) for i, x in enumerate(GRID, 1)]
        for name in ('east', 'west')
    ), 'The authored powder control must calculate both documents'
    result = refuse_second_calc_document(source, command_fault, tmp_path / 'receipt')
    assert result.returncode != 0 and machine_records(result.stdout) == ['error'], (
        'A refused batch must produce exactly one failed terminal record'
    )
    assert (_snapshot(source), _snapshot(external)) == (before, external_before), (
        'The failed batch must restore all files and links and preserve rival drafts and backups'
    )


@pytest.mark.skipif(sys.platform != 'win32', reason='Requires Windows handle sharing')
def test_windows_calc_rolls_back_after_refused_second_document(tmp_path):
    source = _powder(tmp_path / 'source', banks=('east', 'west'))
    control = shutil.copytree(source, tmp_path / 'control')
    result = invoke(python_calc(control))
    assert result.returncode == 0 and all(
        _series(control / f'experiments/{name}.edi') == [(i, x, 5) for i, x in enumerate(GRID, 1)]
        for name in ('east', 'west')
    ), 'The unheld Windows control must publish both experiment series'
    before = _snapshot(source)
    held = source / 'experiments/west.edi'
    with deny_windows_replacement(held):
        assert held.read_bytes() == before[Path('experiments')][Path('west.edi')], (
            'The held document must remain readable so calc reaches publication'
        )
        with pytest.raises(OSError, match=r'west[.]edi'):
            held.replace(held.with_suffix('.probe'))
        result = invoke(python_calc(source))
    assert result.returncode != 0 and machine_records(result.stdout) == ['error'], (
        'The held document must cause one terminal publication error'
    )
    assert held.name in result.stderr, 'The publication error must identify the held document'
    assert _snapshot(source) == before, (
        'Windows sharing refusal must leave both documents byte intact and remove private drafts'
    )


@pytest.mark.skipif(sys.platform != 'win32', reason='Requires Windows handle sharing')
def test_windows_retries_recovery_of_linked_project_after_held_destination(tmp_path):
    source = _powder(tmp_path / 'source', banks=('east', 'west'))
    folder = source / 'experiments'
    external = folder.rename(tmp_path / 'shared-experiments')
    _symlink(external, folder)
    link_target = folder.readlink()
    held = source / 'analysis/beam-monitor.txt'
    held.parent.mkdir(exist_ok=True)
    held.write_bytes(b'earlier monitor counts: 28 31 27\n')
    before, linked_before = _snapshot(source), _snapshot(external)

    # A stopped file-set publication reached its linked folder and replaced a regular member.
    folder.unlink()
    shutil.copytree(external, folder)
    east = folder / 'east.edi'
    east.write_bytes(east.read_bytes() + b'\n# half-published experiment\n')
    run = source / '.crysta-write-held-recovery'
    run.mkdir()
    recovery = held.rename(run / 'old-1')
    later = b'uncommitted monitor counts: 91 97 93\n'
    held.write_bytes(later)
    (run / 'journal').write_bytes(
        (
            'prepared\nfile\t0\t1\texperiments/east.edi\n'
            'file\t1\t1\tanalysis/beam-monitor.txt\n'
            f'link\texperiments\t{link_target}\n'
        ).encode()
    )
    with deny_windows_replacement(held):
        with pytest.raises(OSError, match=r'beam-monitor[.]txt'):
            held.replace(held.with_suffix('.probe'))
        with pytest.raises((OSError, RuntimeError, ValueError)) as error:
            edi.Project.load(source)
        assert held.name in str(error.value) and run.name in str(error.value), (
            'A held restoration must name its refused destination and retained earlier copy'
        )
        assert (
            held.read_bytes() == later
            and recovery.read_bytes() == before[Path('analysis')][Path(held.name)]
        ), 'The held destination stays complete and the earlier contents stay available for retry'
        assert folder.is_symlink() and _snapshot(external) == linked_before, (
            'The first recovery must restore the link and preserve its external target'
        )
    project = edi.Project.load(source)
    assert project.experiments.names == ['east', 'west'] and _snapshot(source) == before, (
        'A load after release must restore the earlier project and clear the journal'
    )


@pytest.mark.parametrize('external', [True, False], ids=['external-grid-copy', 'cif-in-place'])
def test_calc_detects_a_changed_input_after_load(tmp_path, monkeypatch, capsys, external):
    source = _powder(tmp_path / 'source')
    output = tmp_path / 'copy'
    args = ['calc', str(source), '--report', 'machine']
    if external:
        field = tmp_path / 'measurements' / 'east.xye'
        _link_measurements(source, field)
        grid = tuple(value + 200 for value in GRID)
        revision = ''.join(f'{x} {y} 1\n' for x, y in zip(grid, OBSERVED, strict=True))
        background = 5
        args += ['--output', str(output)]
    else:
        member = source / BANK
        field = member.rename(member.with_suffix('.cif'))
        grid = GRID
        background = 11
        revision = field.read_text().replace('c0 0 5', 'c0 0 11')
    original = field.read_text()
    assert original != revision, 'The two fixture generations must carry different authored inputs'
    load = edi.Project.load
    mutations = []

    def edit_after_load(path):
        project = load(path)
        if Path(path) == source and not mutations:
            field.write_text(revision)
            mutations.append(_snapshot(source))
        return project

    monkeypatch.setattr(edi.Project, 'load', edit_after_load)
    status = cli.main(args)
    report = capsys.readouterr()
    assert len(mutations) == 1, 'Calc must load the original project before the authored edit'
    if status:
        assert field.read_text() == revision and _snapshot(source) == mutations[0], (
            'A refused calc must preserve the later authored edit without publishing series'
        )
        assert machine_records(report.out) == ['error'] and not output.exists(), (
            'The refused calculation must leave one terminal error and no output copy'
        )
    else:
        series_path = output / BANK if external else field
        expected = [(i, x, background) for i, x in enumerate(grid, 1)]
        assert _series(series_path) == expected, (
            'Successful publication must use the observation grid and background it saves'
        )
        if external:
            assert _snapshot(source) == mutations[0] and field.read_text() == revision, (
                'A calc copy must preserve the edited observation and original project'
            )


def test_refused_adopting_fit_write_preserves_the_original_project(tmp_path, command_fault):
    commands = [('python', [sys.executable, '-m', 'edi']), ('native', standalone_command())]
    for name, prefix in commands:
        source = tmp_path / name
        specimen(source, 'rounding-sign')
        check_refused_live_fit_publish(source, command_fault, name, prefix)


def check_refused_live_fit_publish(source, command_fault, name, prefix):
    before = _snapshot(source)
    receipt = source.parent / f'{name}-live-replacement.txt'
    target = source.resolve()
    result = invoke(
        [*prefix, 'fit', source, '--report', 'machine'],
        **command_fault,
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
        EDI_COMMAND_PUBLICATION_LIVE_TARGET=str(target.resolve()),
    )
    assert receipt.is_file() and receipt.read_text() == 'live replacement refused\n', (
        f'{name} reaches the live project publication after scratch settlement'
    )
    assert result.returncode != 0, f'{name} reports the refusal of the final live publish'
    assert _snapshot(source) == before, (
        f'{name} preserves the original project and adds no result row after failed publication'
    )


@pytest.mark.parametrize('command', ['crysta', 'edi', 'module'])
@pytest.mark.parametrize('phase', ['early', 'late', 'normal'])
def test_saving_fit_does_not_leave_earlier_success_current(
    tmp_path, command_fault, command, phase
):
    source = tmp_path / 'project'
    specimen(source, 'rounding-sign')
    args, solve_started = fit_arguments(command, source)
    table, earlier = start_with_earlier_success(source, args)
    analysis = source / 'analysis/analysis.edi'
    receipt = tmp_path / 'publication.txt'
    before = _snapshot(source)
    result = invoke(
        args,
        **command_fault,
        EDI_COMMAND_PUBLICATION_RECEIPT=str(receipt),
        EDI_COMMAND_FIT_TABLE=str(table.resolve()),
        EDI_COMMAND_FIT_EARLIER=str(earlier.resolve()),
        EDI_COMMAND_FIT_ANALYSIS=str(analysis.resolve()),
        EDI_COMMAND_FIT_FAILURE=phase,
    )
    witnessed = receipt.read_text().splitlines() if receipt.is_file() else []
    output = result.stdout + result.stderr
    if phase == 'early':
        assert 'earlier table removal refused' in witnessed, (
            'The fault blocks removal of the exact prior live results table'
        )
        assert result.returncode != 0 and table.name in output, (
            'A failed preflight stops the command and names the blocked table'
        )
        assert not solve_started(result.stdout), 'Rejected table retirement stops before any solve'
        assert _snapshot(source) == before, 'A refused preflight leaves every project byte intact'
        return

    assert solve_started(result.stdout), 'The saving command actually enters the solve'
    record = gemmi.cif.read_string('data_analysis\n' + analysis.read_text()).sole_block()
    assert record.find_value('_fit_result.exit_reason') == 'not_physical', (
        'The command committed the physically unsuccessful rounded fit to the project'
    )
    if phase == 'late':
        marker = 'fixture: earlier table removal refused after preflight'
        assert marker in result.stdout and solve_started(result.stdout.split(marker, 1)[0]), (
            'The same earlier table becomes blocked only after a reported solve iteration'
        )
        assert 'earlier table removal refused after preflight' in witnessed, (
            'The late refusal targets the earlier results file that passed preflight'
        )
        assert result.returncode != 0 and table.name in output, (
            'A failed post-fit publication returns an error naming the results table'
        )
        assert any(
            table.name in line
            and re.search(
                r'\bold\b|stale|previous|earlier|not updated|out.of.date', line, re.IGNORECASE
            )
            for line in output.splitlines()
        ), 'The diagnostic names the table and explains that it may be from an earlier fit'
        assert table.read_bytes() == earlier.read_bytes(), (
            'The live table really remains the earlier one named by the error'
        )
    else:
        assert 'saved failure visible without earlier success' in witnessed, (
            'The synchronous observer actually sees the newly saved physical failure'
        )
        assert 'saved failure visible with earlier success' not in witnessed, (
            'No observed publication shows the saved failure together with the old success'
        )
        assert result.returncode == 0, 'Without a filesystem fault the command completes normally'
        with table.open(newline='') as stream:
            (row,) = list(csv.DictReader(stream))
        assert row['fit_result.success'].lower() == 'false', (
            'The new CSV gives the unsuccessful rounded outcome'
        )
        assert row['fit_result.termination'] == 'not_physical', (
            'The new CSV names the physical failure that the saved project records'
        )


def fit_arguments(command, source):
    if command == 'crysta':
        binary = crysta_reference_prefix() / 'bin/crysta'
        return [binary, 'fit', source, '--verbosity', 'compact', '--stream'], (
            lambda output: 'record=progress' in output
        )
    if command == 'module':
        return [sys.executable, '-m', 'edi', 'fit', source, '--report', 'machine', '--stream'], (
            lambda output: 'record=progress' in output
        )
    return [*standalone_command(), 'fit', source, '--report', 'human', '--verbosity', 'full'], (
        lambda output: bool(re.search(r'^\s*[1-9]\d* +\d+\.\d+ +', output, re.MULTILINE))
    )


def start_with_earlier_success(source, args):
    experiment = source / 'experiments/bank.edi'
    authored = experiment.read_text()
    original = '_surface_roughness.pitschke_a 0.4899966'
    assert authored.count(original) == 1, 'The fixture starts just below the independent sign edge'
    experiment.write_text(authored.replace(original, '_surface_roughness.pitschke_a 0.48999'))
    seeded = invoke(args)
    assert seeded.returncode == 0, 'A clearly physical precursor fit completes: ' + seeded.stderr
    table = source / 'analysis/results.csv'
    with table.open(newline='') as stream:
        (prior,) = list(csv.DictReader(stream))
    assert prior['fit_result.success'].lower() == 'true', (
        'The held live table really reports a previous successful fit'
    )
    earlier = source.parent / 'earlier.csv'
    earlier.write_bytes(table.read_bytes())
    experiment.write_text(authored)
    return table, earlier
