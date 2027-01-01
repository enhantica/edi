"""Retained scan inputs are proved before resume can change or discard them."""

import csv
import os
import shutil
import stat
import subprocess
import sys
from pathlib import Path

import edi as engine
import pytest

from tests.fixtures import phase_scan
from tests.fixtures.scan_csv import legacy_scan

FOREIGN_HEADER = 'file_path,fit_result.reduced_chi_square,linked_structure.gone.scale\n'


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('history', ['all-skipped', 'fitted'])
@pytest.mark.parametrize('case', phase_scan.NOTES_CASES)
def test_native_resume_refuses_malformed_notes_and_preserves_them(tmp_path, mode, history, case):
    directory = phase_scan.retained_notes(tmp_path / 'project', engine, case, history, mode)
    notes = directory / 'analysis/scan-notes.csv'
    before = notes.read_bytes(), notes.stat().st_ino
    assert (directory / 'analysis/results.csv').exists() == (history == 'fitted'), (
        'The all-skipped resume witness has retained notes and no results, '
        'while the fitted witness exercises ordinary retained-result validation'
    )
    with pytest.raises((ValueError, RuntimeError)) as refusal:
        engine.Project.load(directory).analysis.fit()
    diagnostic = str(refusal.value)
    assert 'scan-notes.csv' in diagnostic and len(diagnostic.splitlines()) == 1, (
        'Every malformed retained notes shape must cause one explicit native resume diagnostic'
    )
    assert (notes.read_bytes(), notes.stat().st_ino) == before, (
        'Refusing damaged notes must preserve their bytes and inode, including no-results resumes'
    )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('notes_form', ['absent', 'header', 'bare', 'qualified'])
def test_native_resume_accepts_valid_dataset_notes(tmp_path, mode, notes_form):
    directory = phase_scan.materialize(tmp_path / 'project', mode)
    notes = directory / 'analysis/scan-notes.csv'
    if notes_form != 'absent':
        text = 'file_path,negative_points,skipped_dataset,refusal\n'
        if notes_form != 'header':
            name = '01.xy' if notes_form == 'bare' else 'experiments/scan/01.xy'
            text += f'{name},0,False,\n'
        notes.write_text(text)
    engine.Project.load(directory).analysis.fit()
    assert (directory / 'analysis/results.csv').is_file(), (
        'Absent notes, a complete header and one real dataset identity must permit fitting'
    )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_native_resume_refits_the_point_of_a_cut_final_note(tmp_path, mode):
    directory = phase_scan.materialize(tmp_path / 'project', mode)
    files = sorted((directory / 'experiments/scan').glob('*.xy'))
    last = files[-1]
    measured = last.read_bytes()
    for data in files:
        data.write_text(''.join(f'{x:.17g} 0 1\n' for x in phase_scan.support.grid()))
    engine.Project.load(directory).analysis.fit()
    analysis = directory / 'analysis'
    results = analysis / 'results.csv'
    notes = analysis / 'scan-notes.csv'
    complete = notes.read_bytes().splitlines(keepends=True)
    assert len(complete) == len(files) + 1 and not results.exists(), (
        'The first run skipped every input and recorded one complete note per point'
    )
    prefix = b''.join(complete[:-1])
    path = last.relative_to(directory).as_posix()
    notes.write_bytes(prefix + f'{path},99999,True,'.encode())
    last.write_bytes(measured)

    completed = []
    engine.Project.load(directory).analysis.fit(on_file_complete=completed.append)

    assert [Path(row.file_name).name for row in completed] == [last.name], (
        'Resume fits the point of the cut note exactly once and keeps the earlier skips'
    )
    with results.open(newline='') as stream:
        assert [item['file_path'] for item in csv.DictReader(stream)] == [path], (
            'Only the point that now has measured signal acquires a result row'
        )
    assert notes.read_bytes() == prefix, (
        'The complete notes retain their bytes and the partial negative count is discarded'
    )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('history', ['all-skipped', 'fitted'])
def test_native_resume_accepts_complete_retained_history(tmp_path, mode, history):
    directory = phase_scan.materialize(tmp_path / 'project', mode)
    if history == 'all-skipped':
        for data in (directory / 'experiments/scan').glob('*.xy'):
            data.write_text(''.join(f'{x:.17g} 0 1\n' for x in phase_scan.support.grid()))
    engine.Project.load(directory).analysis.fit()
    notes = directory / 'analysis/scan-notes.csv'
    if not notes.exists():
        notes.write_text(
            'file_path,negative_points,skipped_dataset,refusal\nexperiments/scan/01.xy,0,False,\n'
        )
    before = notes.read_bytes()
    output = directory / 'analysis/results.csv'
    completed = []
    engine.Project.load(directory).analysis.fit(on_file_complete=completed.append)
    if history == 'all-skipped':
        assert notes.read_bytes() == before, 'All-skipped history retains its exact notes'
        assert not completed, 'The all-skipped history has no fitted point to seed a new pass'
        assert not output.exists(), 'A second pass that fits no file writes no results either'
    else:
        with output.open(newline='') as stream:
            repeated = list(csv.DictReader(stream))
        assert len(repeated) == len(completed) == 3, (
            'A complete fitted history starts a fresh generation for all measured datasets'
        )
        assert not notes.exists(), 'The new successful generation drops the obsolete note'


def test_a_scan_without_fitted_files_can_be_fitted_after_a_parameter_was_fixed(tmp_path):
    directory = phase_scan.materialize(tmp_path / 'project', 'sequential')
    files = sorted((directory / 'experiments/scan').glob('*.xy'))
    measured = files[1].read_bytes()
    for data in files:
        data.write_text(''.join(f'{x:.17g} 0 1\n' for x in phase_scan.support.grid()))
    for _ in range(2):
        engine.Project.load(directory).analysis.fit()

    files[1].write_bytes(measured)
    project = engine.Project.load(directory)
    kept, fixed = project.free_parameters
    fixed.free = False
    project.analysis.fit()
    with (directory / 'analysis/results.csv').open(newline='') as stream:
        rows = list(csv.DictReader(stream))
    assert [Path(row['file_path']).name for row in rows] == [files[1].name], (
        'The one file with intensities is fitted, whatever is free now'
    )
    assert kept.free and rows[0]['fit_result.success'] == 'True', 'Its fit succeeds'
    with (directory / 'analysis/scan-notes.csv').open(newline='') as stream:
        noted = {Path(row['file_path']).name for row in csv.DictReader(stream)}
    assert noted == {files[0].name, files[2].name}, 'The other two files are still noted'


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_a_results_file_without_rows_counts_as_no_results(tmp_path, mode):
    directory = phase_scan.materialize(tmp_path / 'project', mode)
    output = directory / 'analysis/results.csv'
    # An earlier version left such a file, with the columns that were fitted then.
    output.write_text(FOREIGN_HEADER)
    engine.Project.load(directory).analysis.fit()
    with output.open(newline='') as stream:
        reader = csv.DictReader(stream)
        rows = list(reader)
    assert [Path(row['file_path']).name for row in rows] == ['01.xy', '02.xy', '03.xy'], (
        'A header alone holds no result, so the scan is fitted from its first file'
    )
    assert 'linked_structure.gone.scale' not in reader.fieldnames, (
        'The results have the columns of this fit'
    )


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
def test_a_results_file_with_a_row_of_other_columns_is_refused(tmp_path, mode):
    directory = phase_scan.materialize(tmp_path / 'project', mode)
    output = directory / 'analysis/results.csv'
    output.write_text(FOREIGN_HEADER + 'experiments/scan/01.xy,1.5,2.5\n')
    before = {p.name: p.read_bytes() for p in (directory / 'analysis').iterdir() if p.is_file()}
    with pytest.raises(ValueError, match=r'results\.csv'):
        engine.Project.load(directory).analysis.fit()
    after = {p.name: p.read_bytes() for p in (directory / 'analysis').iterdir() if p.is_file()}
    assert after == before, 'One row is a result to keep, so nothing is written'


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize(
    ('unreadable', 'reason'),
    [(False, 'no intensity above zero'), (True, r'01\.xy')],
    ids=['no-intensity', 'unreadable'],
)
def test_a_new_pass_that_can_fit_no_file_keeps_the_earlier_results(
    tmp_path, mode, unreadable, reason
):
    directory = phase_scan.materialize(tmp_path / 'project', mode)
    engine.Project.load(directory).analysis.fit()
    for data in (directory / 'experiments/scan').glob('*.xy'):
        rows = ''.join(f'{x:.17g} 0 1\n' for x in phase_scan.support.grid())
        data.write_text('not a pattern\n' if unreadable else rows)
    before = {p.name: p.read_bytes() for p in (directory / 'analysis').iterdir() if p.is_file()}
    assert before['results.csv'].count(b'01.xy') == 1, 'The first pass leaves results to keep'
    completed = []
    with pytest.raises(ValueError, match=reason):
        engine.Project.load(directory).analysis.fit(on_file_complete=completed.append)
    assert not completed, 'A refused pass reports no file as fitted'
    after = {p.name: p.read_bytes() for p in (directory / 'analysis').iterdir() if p.is_file()}
    assert after == before, 'A refused pass keeps the results and the notes that were there'


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('with_results', [False, True])
@pytest.mark.parametrize('kind', ['directory', 'fifo'])
def test_native_resume_refuses_nonregular_notes_without_blocking(
    tmp_path, mode, with_results, kind
):

    if kind == 'fifo' and not hasattr(os, 'mkfifo'):
        pytest.skip('The platform cannot construct the optional FIFO file-kind witness')
    directory = phase_scan.materialize(tmp_path / 'project', mode)
    if with_results:
        engine.Project.load(directory).analysis.fit()
    notes = phase_scan.nonregular_notes(directory, kind)
    before = notes.lstat().st_ino, stat.S_IFMT(notes.lstat().st_mode)
    retained = {p.name: p.read_bytes() for p in (directory / 'analysis').iterdir() if p.is_file()}
    code = (
        'import sys; sys.meta_path[:]=[f for f in sys.meta_path '
        'if type(f).__module__!="_crysta_editable"]; '
        'import edi as engine; '
        'engine.Project.load(sys.argv[1]).analysis.fit()'
    )
    try:
        result = subprocess.run(
            [sys.executable, '-c', code, str(directory)],
            env={
                **os.environ,
                'PYTHONPATH': str(Path(engine.__file__).resolve().parents[1])
                + os.pathsep
                + os.environ.get('PYTHONPATH', ''),
            },
            capture_output=True,
            text=True,
            timeout=0.8,
            check=False,
        )
    except subprocess.TimeoutExpired:
        pytest.fail('Native resume must refuse a non-regular notes path before a FIFO open blocks')
    assert result.returncode != 0, (
        'Native resume must distinguish absence from an existing unsupported notes kind'
    )
    assert 'scan-notes.csv' in result.stderr, (
        'The native non-regular notes refusal must identify the retained input path'
    )
    assert (notes.lstat().st_ino, stat.S_IFMT(notes.lstat().st_mode)) == before, (
        'Native refusal must preserve the non-regular source path and its inode'
    )
    assert {
        p.name: p.read_bytes() for p in (directory / 'analysis').iterdir() if p.is_file()
    } == retained, 'Unsupported notes admission must refuse before any analysis output is written'
    if kind == 'directory':
        assert (notes / 'keep').read_text() == 'retained source state\n', (
            'Refusing a notes directory must preserve its retained contents'
        )


@pytest.fixture(scope='module')
def complete_results_history(tmp_path_factory):
    """Reuse immutable complete history; timed node work is only the boundary under test."""
    root = tmp_path_factory.mktemp('complete-results-history')
    histories = {}
    for mode in ('sequential', 'independent'):
        directory = phase_scan.materialize(root / mode, mode)
        engine.Project.load(directory).analysis.fit()
        legacy_scan(directory)
        histories[mode] = directory
    return histories


@pytest.mark.parametrize('mode', ['sequential', 'independent'])
@pytest.mark.parametrize('filename', ['results.csv', 'results-provenance.csv'])
@pytest.mark.parametrize('kind', ['directory', 'fifo', 'absent', 'symlink'])
def test_native_results_state_distinguishes_absence_regular_and_unsupported(
    tmp_path, complete_results_history, mode, filename, kind
):
    if kind == 'fifo' and not hasattr(os, 'mkfifo'):
        pytest.skip('The platform cannot construct the optional FIFO file-kind witness')
    directory = tmp_path / 'project'
    if kind == 'absent' and filename == 'results.csv':
        phase_scan.materialize(directory, mode)
    else:
        shutil.copytree(complete_results_history[mode], directory)
    state = phase_scan.scan_state_path(directory, filename, kind)
    before = state.lstat() if kind != 'absent' else None
    code = (
        'import sys; sys.meta_path[:]=[f for f in sys.meta_path '
        'if type(f).__module__!="_crysta_editable"]; '
        'import edi as engine; engine.Project.load(sys.argv[1]).analysis.fit()'
    )
    try:
        result = subprocess.run(
            [sys.executable, '-c', code, str(directory)],
            env={
                **os.environ,
                'PYTHONPATH': str(Path(engine.__file__).resolve().parents[1])
                + os.pathsep
                + os.environ.get('PYTHONPATH', ''),
            },
            capture_output=True,
            text=True,
            timeout=2,
            check=False,
        )
    except subprocess.TimeoutExpired:
        pytest.fail('Native state admission must refuse unsupported paths before a blocking open')
    if kind in {'absent', 'symlink'}:
        assert result.returncode == 0, (
            'Genuine absence and regular symlinks must remain supported scan state: '
            + result.stderr
        )
    else:
        assert result.returncode != 0, 'Native admission must refuse unsupported results state'
        assert filename in result.stderr, (
            'Native admission must diagnose unsupported results/provenance paths'
        )
        assert (state.lstat().st_ino, stat.S_IFMT(state.lstat().st_mode)) == (
            before.st_ino,
            stat.S_IFMT(before.st_mode),
        ), 'A refused results-state input must retain its inode and file kind'
        if kind == 'directory':
            assert (state / 'keep').read_text() == 'retained source state\n', (
                'Results-state refusal must preserve an existing directory and its contents'
            )
