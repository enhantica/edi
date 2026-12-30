"""Calc and fit output preserve their inputs and require a new destination."""

import ctypes
import errno
import os
import re
import shlex
import shutil
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from threading import Barrier
from zipfile import ZipFile

import edi
import pytest
from edi import __main__ as cli

from conftest import corpus_case_dir
from tests.fixtures.fit_quality.joint_fit_record_repro import _write_project  # noqa: PLC2701

OBSERVED = (8, 12, 17, 23)
GRID = tuple(range(5001, 5005))
BANK = Path('experiments/east.edi')
CELL = Path('structures/crystal.edi')


def _powder(root, *, cell='3', background='5', banks=('east',)):
    root.mkdir()
    _write_project(root, dict.fromkeys(banks, OBSERVED))
    for name in banks:
        bank = root / 'experiments' / f'{name}.edi'
        bank.write_text(bank.read_text().replace('c0 0 5()', f'c0 0 {background}'))
    structure = root / CELL
    structure.write_text(
        structure.read_text().replace('_cell.length_a 3', f'_cell.length_a {cell}')
    )
    return root


def _ended_fit(root):
    """The result of a real fit of another project, for a stand-in to hand to the save."""
    project = edi.Project.load(corpus_case_dir('lif-xray-s1') / 'project')
    project._dry_run_into(root)
    return project.analysis.fit()


def _snapshot(path):
    if path.is_symlink():
        return path.readlink()
    if path.is_dir():
        return {p.relative_to(path): _snapshot(p) for p in path.iterdir()}
    return path.read_bytes() if path.is_file() else None


def _run(command, source, output=None):
    args = [command, str(source), '--threads', '2']
    if output is not None:
        args += ['--output', str(output)]
    return cli.main(args)


def _calc(source, output=None):
    return _run('calc', source, output)


@pytest.fixture
def refuse_before_fit(monkeypatch):
    def unexpected_fit(*_args, **_kwargs):
        raise ValueError('The solver must not run when opening its output is refused')

    monkeypatch.setattr(cli, '_fit', unexpected_fit)


def _zip(project, archive):
    with ZipFile(archive, 'w') as package:
        for path in sorted(project.rglob('*.edi')):
            package.write(path, path.relative_to(project))
    return archive


def _symlink(target, name):
    try:
        name.symlink_to(target, target_is_directory=target.is_dir())
    except OSError:
        pytest.skip('This platform cannot create the alias fixture')
    return name


@pytest.mark.parametrize(
    'case',
    [
        'same-folder',
        'project-file-input',
        'folder-symlink',
        'lexical-alias',
        'parent-symlink',
        'same-archive',
        'archive-hardlink',
        'archive-symlink',
        'existing-file',
        'existing-archive',
    ],
)
def test_calc_output_refuses_unsafe_targets(tmp_path, case, capsys):
    project = source = _powder(tmp_path / 'source')
    parent_alias = None
    if case == 'same-folder':
        output = source
    elif case == 'project-file-input':
        source, output = project / 'project.edi', project
    elif case == 'folder-symlink':
        output = _symlink(source, tmp_path / 'alias')
    elif case == 'lexical-alias':
        output = source / '..' / source.name
    elif case == 'parent-symlink':
        parent_alias = _symlink(tmp_path, tmp_path / 'alias')
        output = parent_alias / source.name
    elif case in {'same-archive', 'archive-hardlink', 'archive-symlink'}:
        source = _zip(project, tmp_path / 'source.zip')
        measured = edi.Project.load(source).experiments['east'].data.intensity_meas
        assert tuple(measured) == OBSERVED, 'The source archive must be a valid powder project'
        output = source
        if case == 'archive-symlink':
            output = _symlink(source, tmp_path / 'alias.zip')
        if case == 'archive-hardlink':
            output = tmp_path / 'alias.zip'
            os.link(source, output)
    elif case == 'existing-archive':
        output = _zip(project, tmp_path / 'prior.zip')
    else:
        output = tmp_path / 'prior.txt'
        output.write_bytes(b'Previous result\n')

    before_source, before_output = _snapshot(source), _snapshot(output)
    before_project = _snapshot(project)
    result = _calc(source, output)
    assert str(output) in capsys.readouterr().err, 'The refusal must name the supplied output path'
    assert _snapshot(source) == before_source, 'Refusal must preserve the input path and content'
    assert _snapshot(output) == before_output, (
        'Refusal must preserve the destination type and bytes'
    )
    assert _snapshot(project) == before_project, 'Refusal must preserve the entire source project'
    if case == 'archive-hardlink':
        assert source.samefile(output), 'Refusal must preserve the archive hard link'
    if parent_alias is not None:
        assert parent_alias.readlink() == tmp_path, 'Refusal must preserve an aliased parent'
    assert result != 0, 'A source alias or an existing file cannot be a calc output folder'


def _series(path):
    header = '_data_calc.intensity_calc\n'
    document = path.read_text()
    assert document.count(header) == 1, 'Calc must write one series for the authored bank'
    rows = document.split(header)[1].strip().splitlines()
    return [tuple(map(float, row.split())) for row in rows]


def _cell_a(project):
    match = re.search(r'^_cell\.length_a\s+(\S+)', (project / CELL).read_text(), re.MULTILINE)
    assert match, 'The output must include the authored cell length'
    return float(match[1])


def _link_measurements(source, data):
    data.parent.mkdir(parents=True)
    data.write_text(''.join(f'{x} {y} 1\n' for x, y in zip(GRID, OBSERVED, strict=True)))
    bank = source / BANK
    body = bank.read_text().split('loop_\n_data.time_of_flight\n', 1)[0]
    link = data.relative_to(source.parent).as_posix()
    bank.write_text(body + f'_data_source.path ../{link}\n')


def test_calc_output_keeps_external_measurements_at_final_depth(tmp_path):
    source = _powder(tmp_path / 'source')
    data = tmp_path / 'measurements' / 'east.xye'
    _link_measurements(source, data)
    before = _snapshot(source), data.read_bytes()
    output = tmp_path / 'runs' / 'today' / 'kept'

    assert _calc(source, output) == 0, 'Calc must accept new parent directories for its output'
    assert (_snapshot(source), data.read_bytes()) == before, (
        'Copying to a new depth must leave the original links and measurements intact'
    )
    declarations = [
        line
        for line in (output / BANK).read_text().splitlines()
        if line.startswith('_data_source.path ')
    ]
    assert len(declarations) == 1, 'The output must retain one measured-data link'
    linked = output / shlex.split(declarations[0])[1]
    assert linked.resolve() == data.resolve(), (
        'The retained link must resolve from the published folder to the original measurement'
    )
    reopened = edi.Project.load(output).experiments['east'].data
    assert (tuple(reopened.axis()), tuple(reopened.intensity_meas)) == (GRID, OBSERVED), (
        'Reopening calc output must recover the authored measured grid and observations'
    )


def test_calc_output_uses_authored_precision_and_saves_rounded_values(tmp_path):
    cell, intercept, slope = '3.123456789', '1.23457', '-1543.2098625'
    origin = 5000
    source = _powder(tmp_path / 'source', cell=cell, background=intercept)
    bank = source / BANK
    bank.write_text(
        bank
        .read_text()
        .replace('_background.origin 5001', f'_background.origin {origin}')
        .replace(f'c0 0 {intercept}\n', f'c0 0 {intercept}\nc1 1 {slope}\n')
    )
    in_place = shutil.copytree(source, tmp_path / 'in-place')
    before = _snapshot(source)
    output = tmp_path / 'output'

    assert _calc(in_place) == 0, 'The authored fixed model must calculate in place'
    assert _calc(source, output) == 0, 'The same fixed model must calculate with an output folder'
    # d = TOF / 1000 exceeds the largest spacing. At the final point the linear background
    # nearly cancels. Its abscissa is x / origin - 1 (Crysta ADR-0077).
    reference, copied = _series(in_place / BANK), _series(output / BANK)
    assert [row[:2] for row in reference] == list(enumerate(GRID, 1)), (
        'The in-place series must cover the authored point IDs and grid'
    )
    expected = [float(intercept) + float(slope) * (x / origin - 1) for x in GRID]
    assert [row[2] for row in reference] == pytest.approx(expected, rel=5e-6, abs=1e-10), (
        'The in-place intensities must follow the authored linear background'
    )
    assert copied == reference, 'Both calc modes must return the same calculated series'
    saved_slope = '-1543.21'
    # Crysta ADR-0092 §7 specifies six significant digits for fixed values without an s.u.
    assert _cell_a(output) == 3.12346, (
        'The copy must save the fixed cell length to six significant digits'
    )
    assert ['c1', '1', saved_slope] in [
        line.split() for line in (output / BANK).read_text().splitlines()
    ], 'The copy must save the fixed background slope to six significant digits'
    assert _calc(output) == 0, 'The published fixed model must reopen and calculate'
    reopened = _series(output / BANK)
    assert [row[:2] for row in reopened] == [row[:2] for row in reference], (
        'The reopened copy must calculate on the original point IDs and grid'
    )
    saved_expected = [float(intercept) + float(saved_slope) * (x / origin - 1) for x in GRID]
    assert [row[2] for row in reopened] == pytest.approx(saved_expected, rel=5e-6, abs=1e-10), (
        'Recalculating the reopened copy must use its saved background slope'
    )
    assert _snapshot(source) == before, 'Calculating a copy must preserve the authored input files'


def test_new_calc_output_uses_one_source_snapshot(tmp_path, monkeypatch, capsys):
    source = _powder(tmp_path / 'source', cell='3.1', background='7')
    output = tmp_path / 'output'
    calculate = edi.Analysis.calculate
    later_cell = '4.002'
    edits = []

    def edit_source_after_calculation(analysis):
        calculate(analysis)
        structure = source / CELL
        structure.write_text(
            structure.read_text().replace('_cell.length_a 3.1', f'_cell.length_a {later_cell}')
        )
        edits.append(_cell_a(source))

    monkeypatch.setattr(edi.Analysis, 'calculate', edit_source_after_calculation)
    assert _calc(source, output) != 0, (
        'ADR-0137 refuses calc publication after the authored source changes'
    )
    refusal = capsys.readouterr().err
    assert str(source) in refusal and 'changed' in refusal.lower(), (
        'The refusal names the changed source before any output is published: ' + refusal
    )
    assert edits == [float(later_cell)], 'The source edit must reach disk after the calculation'
    assert not output.exists(), 'No older snapshot may be published after the newer edit'
    assert _cell_a(source) == float(later_cell), 'Refusal preserves the newer source edit'
    monkeypatch.setattr(edi.Analysis, 'calculate', calculate)
    assert _calc(source, output) == 0, 'The same destination remains usable after the refusal'
    assert _cell_a(output) == float(later_cell), 'Retry publishes the newest source snapshot'
    assert _series(output / BANK) == [(i, x, 7) for i, x in enumerate(GRID, 1)], (
        'Retry publishes a complete calculated series for the newest source model'
    )


@pytest.mark.parametrize('command', ['calc', 'fit'])
@pytest.mark.parametrize(
    'kind', ['file', 'archive', 'empty', 'occupied', 'project', 'dangling-link']
)
@pytest.mark.usefixtures('refuse_before_fit')
def test_output_refuses_an_existing_destination(tmp_path, command, kind, capsys):
    source = _powder(tmp_path / 'source')
    output = tmp_path / 'previous'
    if kind == 'file':
        output.write_bytes(b'Previous result\n')
    elif kind == 'archive':
        output = _zip(source, output.with_suffix('.zip'))
    elif kind == 'project':
        _powder(output, cell='3.2', background='8')
    elif kind == 'dangling-link':
        _symlink(tmp_path / 'missing', output)
    else:
        output.mkdir()
        if kind == 'occupied':
            (output / 'notes.txt').write_bytes(b'Previous notes\n')

    before = _snapshot(tmp_path)
    result = _run(command, source, output)
    assert _snapshot(tmp_path) == before, (
        'Refusal must preserve the inputs and existing destination'
    )
    assert result != 0, 'An existing destination must be refused'
    assert str(output) in capsys.readouterr().err, 'The refusal must name the supplied output path'


def test_calc_refuses_existing_output_for_a_single_crystal(tmp_path, capsys):
    fixture = Path(__file__).parents[2] / 'fixtures' / 'fittability' / 'projects' / 'single'
    source = shutil.copytree(fixture, tmp_path / 'source')
    output = tmp_path / 'previous'
    output.write_bytes(b'Previous result\n')
    before = _snapshot(tmp_path)

    result = _calc(source, output)
    assert _snapshot(tmp_path) == before, 'Refusal must preserve the reflections and destination'
    assert result != 0, 'An explicit calc output must be new even for a single-crystal project'
    assert str(output) in capsys.readouterr().err, 'The refusal must name the supplied output path'


@pytest.mark.parametrize('command', ['calc', 'fit'])
@pytest.mark.usefixtures('refuse_before_fit')
def test_output_refuses_a_project_holding_source_measurements(tmp_path, command, capsys):
    source = _powder(tmp_path / 'source', cell='3.1', background='7')
    output = _powder(tmp_path / 'previous', cell='3.2', background='8')
    data = output / 'measurements' / 'east.xye'
    _link_measurements(source, data)
    measured = edi.Project.load(source).experiments['east'].data
    assert (tuple(measured.axis()), tuple(measured.intensity_meas)) == (GRID, OBSERVED), (
        'The source must read its measurements from inside the existing output project'
    )
    before = _snapshot(tmp_path)

    result = _run(command, source, output)
    assert _snapshot(tmp_path) == before, (
        'Refusal must keep the entire destination, source project and linked measurement'
    )
    assert result != 0, 'An existing project folder must be refused'
    assert str(output) in capsys.readouterr().err, 'The refusal must name the supplied output path'
    measured = edi.Project.load(source).experiments['east'].data
    assert (tuple(measured.axis()), tuple(measured.intensity_meas)) == (GRID, OBSERVED), (
        'The source must reopen with the same linked observations after refusal'
    )


@pytest.mark.parametrize('command', ['calc', 'fit'])
@pytest.mark.parametrize('kind', ['file', 'empty', 'occupied'])
@pytest.mark.usefixtures('refuse_before_fit')
def test_output_refuses_a_destination_created_during_the_run(
    tmp_path, monkeypatch, capsys, command, kind
):
    source = _powder(tmp_path / 'source')
    output = tmp_path / 'output'
    before_source = _snapshot(source)
    method = '_write_series' if command == 'calc' else '_make_parents'
    finish = getattr(cli, method)
    created = []

    def finish_with_competing_output(*args, **kwargs):
        result = finish(*args, **kwargs)
        assert not output.exists(), 'The destination must remain absent until the competing write'
        if kind == 'file':
            output.write_bytes(b'Arrived during the run\n')
        else:
            output.mkdir()
            if kind == 'occupied':
                (output / 'notes.txt').write_bytes(b'Arrived during the run\n')
        created.append(_snapshot(output))
        return result

    monkeypatch.setattr(cli, method, finish_with_competing_output)
    result = _run(command, source, output)
    assert len(created) == 1, 'The destination must remain absent until the competing write'
    assert _snapshot(output) == created[0], 'The destination created during the run must survive'
    assert result != 0, 'Publication must refuse a destination created during the run'
    diagnostic = capsys.readouterr().err
    assert str(output) in diagnostic, 'The late refusal must name the output path'
    assert _snapshot(source) == before_source, 'The late refusal must preserve all source inputs'
    private = set(tmp_path.iterdir()) - {source, output}
    if command == 'calc':
        assert not private, 'A refused calc must remove its private staging files'
    else:
        assert len(private) == 1, 'A refused fit must retain its initial project save'
        (recovery,) = private
        assert str(recovery) in diagnostic and edi.Project.load(recovery).experiments, (
            'The fit refusal must name the reopenable copy it kept'
        )


@pytest.fixture
def interpose_output_move(monkeypatch):
    def install(before_move):
        def wrap(move, *, path_index=1):
            def watched(*args, **kwargs):
                before_move(Path(os.fsdecode(args[path_index])))
                return move(*args, **kwargs)

            return watched

        monkeypatch.setattr(os, 'rename', wrap(os.rename))
        monkeypatch.setattr(os, 'replace', wrap(os.replace))
        if os.name == 'nt':
            return
        load_library = ctypes.CDLL

        def load_with_watched_rename(name, *args, **kwargs):
            library = load_library(name, *args, **kwargs)
            if name is None and kwargs.get('use_errno'):
                symbol, index = ('renamex_np', 1) if sys.platform == 'darwin' else ('renameat2', 3)
                setattr(library, symbol, wrap(getattr(library, symbol), path_index=index))
            return library

        monkeypatch.setattr(ctypes, 'CDLL', load_with_watched_rename)

    return install


def test_calc_output_cleans_staging_on_failed_publication(tmp_path, interpose_output_move):
    banks = ('east', 'west')
    source = _powder(tmp_path / 'source', cell='3.1', background='7', banks=banks)
    output = tmp_path / 'output'
    before_source = _snapshot(source)
    bank_paths = {output / 'experiments' / f'{name}.edi' for name in banks}
    published_banks = set()
    refused = []

    def reject_output_move(destination):
        if not refused and (
            destination == output or (published_banks and destination in bank_paths)
        ):
            failure = PermissionError(errno.EACCES, 'publication refused', str(destination))
            refused.append(failure)
            raise failure
        if destination in bank_paths:
            published_banks.add(destination)

    interpose_output_move(reject_output_move)

    result = _calc(source, output)
    assert refused, 'The injected failure must reach publication into the new destination'
    assert result != 0, 'Calc must report the publication failure'
    assert not output.exists(), 'A failed publish must leave no partial output'
    assert _snapshot(source) == before_source, 'A failed publish must preserve the source'
    assert {path.name for path in tmp_path.iterdir()} == {'source'}, (
        'A failed publish must remove its private staging folder'
    )


def test_fit_output_retains_a_write_during_initial_save(tmp_path, monkeypatch, capsys):
    source = _powder(tmp_path / 'source')
    output = tmp_path / 'output'
    before_source = _snapshot(source)
    measurement = b'5001 42 1\n5002 31 1\n'
    competing_file = output / 'check' / 'east.xye'
    save_as = edi.Project._save_as_silent
    writes = []

    def write_measurement_before_save(project, destination):
        competing_file.parent.mkdir(parents=True)
        competing_file.write_bytes(measurement)
        writes.append(_snapshot(output))
        return save_as(project, destination)

    monkeypatch.setattr(edi.Project, '_save_as_silent', write_measurement_before_save)

    def refuse_solver(*_args, **_kwargs):
        raise ValueError('controlled solver refusal')

    monkeypatch.setattr(cli, '_fit', refuse_solver)

    result = _run('fit', source, output)
    assert len(writes) == 1, 'The competing writer must run inside initial native Save As'
    assert _snapshot(output) == writes[0], (
        'Initial Save As must preserve the measurement and every entry at the competing path'
    )
    assert result != 0, 'Fit must refuse to publish over the competing measurement'
    diagnostic = capsys.readouterr().err
    assert str(output) in diagnostic, 'Fit refusal must name the competing destination'
    assert _snapshot(source) == before_source, 'Initial Save As must preserve the source inputs'
    private = set(tmp_path.iterdir()) - {source, output}
    assert len(private) == 1, 'Refused fit publication must leave exactly one private copy'
    (recovery,) = private
    assert str(recovery) in diagnostic and edi.Project.load(recovery).experiments, (
        'Fit refusal must name the private project saved before the solver'
    )


def test_fit_output_preserves_a_recovery_sibling_used_as_input(
    tmp_path, tmp_path_factory, monkeypatch
):
    output = tmp_path / 'output'
    source = _powder(tmp_path / 'output.edi-save-previous', background='5()')
    before_source = _snapshot(source)
    fitted_background = 13.25
    ended = _ended_fit(tmp_path_factory.mktemp('fit'))

    def change_working_model(project, _verbosity, *, keep, **_report_options):
        project.experiments['east'].background_terms[0].coef.value = fitted_background
        keep(ended)
        return 0

    monkeypatch.setattr(cli, '_run_machine', change_working_model)

    result = cli.main(['fit', str(source), '--output', str(output), '--report', 'machine'])
    assert _snapshot(source) == before_source, 'Fit must preserve the entire recovery source tree'
    assert result == 0, 'The recovered project must fit into its absent canonical folder'
    bank = edi.Project.load(output).experiments['east']
    assert tuple(bank.data.intensity_meas) == OBSERVED, (
        'The fitted output must reopen with the measurements from the recovery source'
    )
    assert bank.background_terms[0].coef.value == fitted_background, (
        'The output must include the working model saved after a successful fit'
    )
    assert {path.name for path in tmp_path.iterdir()} == {source.name, output.name}, (
        'Successful fit publication must leave just the recovery source and complete output'
    )


def test_fit_output_preserves_a_project_arriving_before_final_save(
    tmp_path, tmp_path_factory, monkeypatch, capsys
):
    source = _powder(tmp_path / 'source', background='5()')
    output = tmp_path / 'output'
    before_source = _snapshot(source)
    competitor = _powder(tmp_path / 'competitor', cell='3.2', background='19')
    before_competitor = _snapshot(competitor)
    save = edi.Project._save_fitted
    persisted = []
    ended = _ended_fit(tmp_path_factory.mktemp('fit'))

    def move_competing_project_after_fit(project, _verbosity, *, keep, **_report_options):
        project.experiments['east'].background_terms[0].coef.value = 13.25
        if output.exists():
            output.rename(tmp_path / 'displaced')
        competitor.rename(output)
        keep(ended)
        return 0

    def record_final_save(project, outcome, overwrite):
        assert outcome is ended, 'The final save must receive the result of the ended fit'
        result = save(project, outcome, overwrite)
        persisted.append(Path(project.location))
        return result

    monkeypatch.setattr(cli, '_run_machine', move_competing_project_after_fit)
    monkeypatch.setattr(edi.Project, '_save_fitted', record_final_save)

    result = cli.main(['fit', str(source), '--output', str(output), '--report', 'machine'])
    assert len(persisted) == 1, 'A successful fit must reach its final native save'
    assert _snapshot(output) == before_competitor, (
        'Final fit persistence must keep the rival project'
    )
    assert persisted[0].parent == output.parent and persisted[0] != output, (
        'Final fit persistence must write the private sibling copy'
    )
    assert result != 0, 'Fit must refuse to publish over the newly arrived project'
    diagnostic = capsys.readouterr().err
    assert str(output) in diagnostic, 'Fit refusal must name the competing project path'
    assert _snapshot(source) == before_source, 'Final fit persistence must keep the source inputs'
    assert set(tmp_path.iterdir()) == {source, output, persisted[0]}, (
        'Fit must retain the fitted private project as its only recovery copy'
    )
    assert str(persisted[0]) in diagnostic, 'Fit refusal must report the actual recovery location'
    bank = edi.Project.load(persisted[0]).experiments['east']
    assert bank.background_terms[0].coef.value == 13.25, (
        'The recovery copy must include the working model from the final fit save'
    )


def test_calc_output_keeps_an_empty_folder_arriving_at_the_move(
    tmp_path, interpose_output_move, capsys
):
    source = _powder(tmp_path / 'source')
    output = tmp_path / 'output'
    before_source = _snapshot(source)
    created = []

    def create_competing_folder(destination):
        if destination == output:
            if output.exists():
                output.rmdir()
            output.mkdir()
            created.append(output.stat())

    interpose_output_move(create_competing_folder)

    result = _calc(source, output)
    assert len(created) == 1, 'A competing folder must arrive at the actual publication move'
    assert output.is_dir() and not list(output.iterdir()), (
        'Publication must preserve the empty folder created by the other writer'
    )
    assert os.path.samestat(output.stat(), created[0]), (
        'Publication must keep the same directory entry created by the other writer'
    )
    assert result != 0, 'Calc must refuse the empty destination created during publication'
    assert str(output) in capsys.readouterr().err, 'Calc refusal must name the competing path'
    assert _snapshot(source) == before_source, 'Calc must keep the source on late refusal'
    assert {path.name for path in tmp_path.iterdir()} == {'source', 'output'}, (
        'Calc must clean only its private failed stage'
    )


def test_two_concurrent_calcs_publish_exactly_one_complete_output(tmp_path, monkeypatch, capsys):
    east = _powder(tmp_path / 'east', cell='3.1', background='7', banks=('east', 'west'))
    west = _powder(tmp_path / 'west', cell='3.2', background='9', banks=('east', 'west'))
    output = tmp_path / 'output'
    before = (_snapshot(east), _snapshot(west))
    ready = Barrier(2, timeout=10)
    publish = cli._publish

    def meet_at_publication(staged, destination, project):
        assert not output.exists(), 'Both completed calculations must await a private publication'
        ready.wait()
        return publish(staged, destination, project)

    monkeypatch.setattr(cli, '_publish', meet_at_publication)

    with ThreadPoolExecutor(max_workers=2) as workers:
        east_run = workers.submit(_calc, east, output)
        west_run = workers.submit(_calc, west, output)
        exits = (east_run.result(), west_run.result())

    assert sum(code == 0 for code in exits) == 1, 'Exactly one concurrent calc may publish'
    cell, background = (3.1, 7) if exits[0] == 0 else (3.2, 9)
    assert _cell_a(output) == cell, 'The output project must contain the winning source model'
    expected = [(i, x, background) for i, x in enumerate(GRID, 1)]
    for name in ('east', 'west'):
        assert _series(output / 'experiments' / f'{name}.edi') == expected, (
            'Every output bank must contain the complete calculated series of the same winner'
        )
    assert (_snapshot(east), _snapshot(west)) == before, 'Both calc source trees must survive'
    assert {path.name for path in tmp_path.iterdir()} == {'east', 'west', 'output'}, (
        'The winning and refused calc must leave no private publication folders'
    )
    assert str(output) in capsys.readouterr().err, 'The losing calc must name the contested path'
