# SPDX-License-Identifier: BSD-3-Clause
"""What `edi calc` and a fit write, on a project whose answers are known without the engine.

Each bank holds only a constant background: the grid lies beyond the crystal's largest d-spacing.
The calculated value is that constant, and the fit's answer is the mean of the observations.
"""

from __future__ import annotations

import csv
import json
import math
import os
import re
import runpy
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

import edi
import pytest
from edi import __main__ as cli

from tools.testing.project_fixtures import fixture_project

FIXTURE = Path(__file__).parent / 'fixtures' / 'fit_quality' / 'joint_fit_record_repro.py'
OBSERVED = {'east': (8, 8, 12, 12), 'west': (17, 17, 23, 23)}
EXCLUDED = (
    'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n1 5000.5 5001.5\n'
)


def _project(root: Path, banks: tuple[str, ...], mode: str) -> Path:
    root.mkdir()
    runpy.run_path(str(FIXTURE))['_write_project'](root, {bank: OBSERVED[bank] for bank in banks})
    (root / 'analysis/analysis.edi').write_text(
        f'_edi.schema_version 3\n_fitting_mode.type {mode}\n'
    )
    return root


def _grouped(root: Path) -> Path:
    """Both banks in one file, `pair.edi`."""
    _project(root, tuple(OBSERVED), 'joint')
    files = [root / 'experiments' / f'{bank}.edi' for bank in OBSERVED]
    (root / 'experiments/pair.edi').write_text('\n'.join(path.read_text() for path in files))
    for path in files:
        path.unlink()
    return root


def _edi(*arguments: object) -> dict[str, str]:
    result = subprocess.run(
        [sys.executable, '-m', 'edi', *map(str, arguments), '--verbosity', 'compact'],
        env={**os.environ, 'OMP_NUM_THREADS': '2'},
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    assert result.returncode == 0, result.stderr[-500:]
    return dict(line.split('=', 1) for line in result.stdout.splitlines() if '=' in line)


def _rows(root: Path, name: str) -> list[dict[str, str]]:
    with (root / 'analysis' / name).open(newline='') as source:
        return list(csv.DictReader(source))


def test_calc_writes_each_bank_into_its_own_block(tmp_path: Path) -> None:
    separate = _project(tmp_path / 'separate', ('east', 'west'), 'joint')
    grouped = _grouped(tmp_path / 'grouped')
    for _ in range(2):  # a second run adds no second series
        assert _edi('calc', grouped)['checksum'] == _edi('calc', separate)['checksum']
        expected = [(separate / f'experiments/{bank}.edi').read_text() for bank in OBSERVED]
        assert (grouped / 'experiments/pair.edi').read_text() == '\n'.join(expected)
        assert all(text.count('_data_calc.intensity_calc') == 1 for text in expected)


@pytest.mark.parametrize(
    'own', ['_my.note kept\n', 'loop_\n_my.id\n_my.value\n1 2.5\n', '# my comment\n']
)
def test_calc_keeps_what_follows_the_series(tmp_path: Path, own: str) -> None:
    grouped = _grouped(tmp_path / 'grouped')
    pair = grouped / 'experiments/pair.edi'
    first, second = pair.read_text().split('\ndata_west')
    pair.write_text(
        first.replace('loop_\n_data.', EXCLUDED + 'loop_\n_data.', 1) + '\ndata_west' + second
    )
    _edi('calc', grouped)
    first, second = pair.read_text().split('\ndata_west')
    text = first + own + '\ndata_west' + second + own
    pair.write_text(text)
    _edi('calc', grouped)
    assert pair.read_text() == text


@pytest.mark.parametrize('header', ['  data_', 'DATA_'])
def test_calc_finds_a_bank_as_the_loader_does(tmp_path: Path, header: str) -> None:
    plain, changed = _grouped(tmp_path / 'plain'), _grouped(tmp_path / 'changed')
    pair = changed / 'experiments/pair.edi'
    pair.write_text(re.sub(r'(?m)^data_', header, pair.read_text()))
    _edi('calc', plain)
    _edi('calc', changed)
    expected = (plain / 'experiments/pair.edi').read_text()
    assert pair.read_text() == re.sub(r'(?m)^data_', header, expected)


def test_calc_keeps_the_line_ends(tmp_path: Path) -> None:
    grouped = _grouped(tmp_path / 'grouped')
    _edi('calc', grouped)
    pair = grouped / 'experiments/pair.edi'
    windows = pair.read_text().replace('\n', '\r\n').encode()
    pair.write_bytes(windows)
    _edi('calc', grouped)
    assert pair.read_bytes() == windows


def test_the_checksum_skips_excluded_rows(tmp_path: Path) -> None:
    root = _project(tmp_path / 'one', ('east',), 'single')
    path = root / 'experiments/east.edi'
    assert float(_edi('calc', root, '--dry')['checksum']) == pytest.approx(4 * 5)
    path.write_text(path.read_text().replace('loop_\n_data.', EXCLUDED + 'loop_\n_data.', 1))
    assert float(_edi('calc', root, '--dry')['checksum']) == pytest.approx(3 * 5)


# What calc adds: one marked series block per bank. Anything else in the file is the user's.
SERIES = re.compile(
    r'# --- calculated series[^\n]*\nloop_\n(?:_data_calc\.[^\n]*\n)+(?:\d[^\n]*\n?)*'
)
AUTHORED = '# a note on this bank\n_my.note kept\nloop_\n_my.id\n_my.value\n1 2.5\n'
MIXED = Path(__file__).parent / 'fixtures' / 'fittability' / 'projects' / 'mixed'


def _auto(text: str) -> str:
    """Auto background with an estimate due (no record of its source), and authored lines."""
    origin = '_background.origin 5001\n'
    assert text.count(origin) == text.count('data_')
    return text.replace(origin, origin + '_background_estimate.mode auto\n' + AUTHORED)


@pytest.mark.parametrize('layout', ['single', 'grouped'])
def test_calc_with_an_estimate_due_writes_only_the_series(tmp_path: Path, layout: str) -> None:
    if layout == 'single':
        root = _project(tmp_path / 'one', ('east',), 'single')
        path = root / 'experiments/east.edi'
    else:
        root = _grouped(tmp_path / 'grouped')
        path = root / 'experiments/pair.edi'
    authored = _auto(path.read_text())
    path.write_text(authored)
    for _ in range(2):  # the estimate stays due: it is used in memory, never saved
        _edi('calc', root)
        written = path.read_text()
        assert written.count('_data_calc.intensity_calc') == authored.count('data_')
        assert SERIES.sub('', written) == authored


def test_calc_leaves_a_single_crystal_file_alone(tmp_path: Path) -> None:
    root = tmp_path / 'mixed'
    shutil.copytree(MIXED, root)
    crystal, powder = root / 'experiments/bank.edi', root / 'experiments/powder.edi'
    for path in (crystal, powder):
        path.write_text(path.read_text() + AUTHORED)
    before = {path: path.read_bytes() for path in root.rglob('*') if path.is_file()}
    # Six powder points and the three measured reflections, each calculated.
    assert _edi('calc', root)['n_points'] == '9'
    after = {path: path.read_bytes() for path in root.rglob('*') if path.is_file()}
    assert after.keys() == before.keys()
    assert {path for path in before if after[path] != before[path]} == {powder}
    assert SERIES.sub('', powder.read_text()) == before[powder].decode()


SINGLE = MIXED.parent / 'single'


def _tree(root: Path) -> dict[Path, bytes]:
    return {
        path.relative_to(root): path.read_bytes() for path in root.rglob('*') if path.is_file()
    }


def _calc_into(source: Path, output: Path) -> subprocess.CompletedProcess[str]:
    return subprocess.run(
        [sys.executable, '-m', 'edi', 'calc', str(source), '--output', str(output)],
        env={**os.environ, 'OMP_NUM_THREADS': '2'},
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )


@pytest.mark.parametrize('form', ['folder', 'zip'])
def test_calc_saves_its_output_copy_with_only_the_powder_series(tmp_path: Path, form: str) -> None:
    source = tmp_path / 'mixed'
    shutil.copytree(MIXED, source)
    archive = form == 'zip'
    if archive:
        command = ['export', str(source), '-o', str(tmp_path / 'mixed.zip')]
        subprocess.run([sys.executable, '-m', 'edi', *command], check=True, timeout=60)
        source = tmp_path / 'mixed.zip'
    before = source.read_bytes() if archive else _tree(source)
    output = tmp_path / 'kept'
    result = _calc_into(source, output)
    assert result.returncode == 0, result.stderr[-500:]
    assert (source.read_bytes() if archive else _tree(source)) == before
    assert '_data_calc' in (output / 'experiments/powder.edi').read_text()
    assert '_data_calc' not in (output / 'experiments/bank.edi').read_text()


def test_calc_with_nothing_to_write_creates_no_output(tmp_path: Path) -> None:
    output = tmp_path / 'kept'
    result = _calc_into(SINGLE, output)
    assert result.returncode == 0, result.stderr[-500:]
    assert not output.exists()


def test_a_refused_calc_creates_no_output(tmp_path: Path) -> None:
    # A 40 40 40 reflection lies beyond the wavelength's reach. Reflection admission refuses it
    # before any background is estimated or any bank calculated, so this is an early refusal; a
    # refusal while the series are made is the next test's.
    source = tmp_path / 'mixed'
    shutil.copytree(MIXED, source)
    crystal = source / 'experiments/bank.edi'
    crystal.write_text(crystal.read_text().replace('\n4 1 3 ', '\n40 40 40 '))
    before = _tree(source)
    output = tmp_path / 'kept'
    result = _calc_into(source, output)
    assert result.returncode != 0
    assert not output.exists()
    assert _tree(source) == before


def test_a_refusal_while_the_series_are_made_leaves_no_output(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    source = _project(tmp_path / 'one', ('east',), 'single')
    before = _tree(source)

    def refuse(*_: object) -> str:
        raise ValueError('refused while the series were made')

    monkeypatch.setattr(edi, '_with_calculated_series', refuse)
    output = tmp_path / 'kept'
    assert cli.main(['calc', str(source), '--output', str(output)]) != 0
    assert not output.exists()
    # Nothing is left beside it either.
    assert sorted(path.name for path in tmp_path.iterdir()) == ['one']
    assert _tree(source) == before


def _saved_as_loaded(source: Path, copy: Path) -> Path:
    """The project saved as it loads, before anything is calculated: what --output starts from."""
    code = 'import sys, edi; edi.Project.load(sys.argv[1])._save_as_silent(sys.argv[2])'
    subprocess.run(
        [sys.executable, '-c', code, str(source), str(copy)],
        env={**os.environ, 'OMP_NUM_THREADS': '2'},
        check=True,
        timeout=60,
    )
    return copy


def test_calc_output_keeps_the_estimate_in_memory(tmp_path: Path) -> None:
    source = _project(tmp_path / 'one', ('east',), 'single')
    path = source / 'experiments/east.edi'
    path.write_text(_auto(path.read_text()))
    expected = (_saved_as_loaded(source, tmp_path / 'loaded') / 'experiments/east.edi').read_text()
    output = tmp_path / 'kept'
    result = _calc_into(source, output)
    assert result.returncode == 0, result.stderr[-500:]
    written = (output / 'experiments/east.edi').read_text()
    assert written.count('_data_calc.intensity_calc') == 1
    # The series is the only change a calculation makes: the due estimate is not saved.
    assert SERIES.sub('', written) == expected
    assert sorted(path.name for path in tmp_path.iterdir()) == ['kept', 'loaded', 'one']


def test_calc_of_a_project_file_writes_into_its_folder(tmp_path: Path) -> None:
    root = _project(tmp_path / 'one', ('east',), 'single')
    path = root / 'experiments/east.edi'
    before = path.read_text()
    _edi('calc', root / 'project.edi')
    written = path.read_text()
    assert written.count('_data_calc.intensity_calc') == 1
    assert SERIES.sub('', written) == before


@pytest.mark.parametrize('banks', [('east',), ('east', 'west')])
def test_a_fit_records_its_agreement_factors(banks: tuple[str, ...], tmp_path: Path) -> None:
    root = _project(tmp_path / 'fit', banks, 'joint' if len(banks) > 1 else 'single')
    _edi('fit', root, '--report', 'machine')
    values = [value for bank in banks for value in OBSERVED[bank]]
    residual = {
        bank: [value - math.fsum(OBSERVED[bank]) / 4 for value in OBSERVED[bank]] for bank in banks
    }
    every = [value for bank in banks for value in residual[bank]]
    squares = math.fsum(value**2 for value in values)
    (pooled,) = _rows(root, 'results.csv')
    assert float(pooled['fit_result.r_p']) == pytest.approx(
        math.fsum(map(abs, every)) / math.fsum(values), rel=5e-6
    )
    assert float(pooled['fit_result.r_wp']) == pytest.approx(
        math.sqrt(math.fsum(value**2 for value in every) / squares), rel=5e-6
    )
    assert float(pooled['fit_result.r_exp']) == pytest.approx(
        math.sqrt((len(values) - len(banks)) / squares), rel=5e-6
    )
    rows = {row['experiment']: row for row in _rows(root, 'results_experiments.csv')}
    assert set(rows) == set(banks)
    for bank, row in rows.items():
        assert row['fit_result.n_data_points'] == '4'
        assert float(row['fit_result.chi_square']) == pytest.approx(
            math.fsum(value**2 for value in residual[bank])
        )


def test_a_joint_fit_pools_a_bank_that_matches_exactly(tmp_path: Path) -> None:
    # The flat bank equals the background's start, so its residual is zero, yet its observed
    # intensity still belongs in the pooled Rwp's denominator.
    root = tmp_path / 'exact'
    root.mkdir()
    observed = {'east': OBSERVED['east'], 'flat': (5, 5, 5, 5)}
    runpy.run_path(str(FIXTURE))['_write_project'](root, observed)
    _edi('fit', root, '--report', 'machine')
    east = OBSERVED['east']
    residual = [value - math.fsum(east) / 4 for value in east]
    squares = math.fsum(value**2 for bank in observed.values() for value in bank)
    rows = {row['experiment']: row for row in _rows(root, 'results_experiments.csv')}
    assert float(rows['flat']['fit_result.chi_square']) == 0.0
    (pooled,) = _rows(root, 'results.csv')
    assert float(pooled['fit_result.r_wp']) == pytest.approx(
        math.sqrt(math.fsum(value**2 for value in residual) / squares), rel=5e-6
    )


def test_a_single_crystal_fit_keeps_the_reflections_it_fitted(tmp_path: Path) -> None:
    # The sigma cutoff and merging leave fewer reflections than were measured: the fit's record
    # counts those it fitted, never every measured one.
    source = Path(__file__).parent / 'fixtures/fitting_correctness/admission_project'
    root = shutil.copytree(source, tmp_path / 'crystal', ignore=shutil.ignore_patterns('*.json'))
    used = json.loads((source / 'reference.json').read_text())['bank']['used']
    report = _edi('fit', root, '--report', 'machine')
    assert report['n_points_loaded'] == '13'
    assert int(report['n_points_fitted']) == used


def test_independent_fits_record_the_whole_run(tmp_path: Path) -> None:
    root = _project(tmp_path / 'independent', ('east', 'west'), 'independent')
    structure = (root / 'structures/crystal.edi').read_text()
    (root / 'structures/other.edi').write_text(structure.replace('data_crystal', 'data_other'))
    west = root / 'experiments/west.edi'
    west.write_text(west.read_text().replace('\ncrystal 1\n', '\nother 1\n'))
    _edi('fit', root, '--report', 'machine')
    (pooled,) = _rows(root, 'results.csv')
    assert (pooled['point'], pooled['fit_result.success']) == ('fit', 'True'), (
        'The independent record describes both converged fits as one run'
    )
    banks = _rows(root, 'results_experiments.csv')
    assert [(row['point'], row['experiment']) for row in banks] == [
        ('fit', 'east'),
        ('fit', 'west'),
    ], 'Both independent experiments have their own result row'


def test_the_report_names_the_file_that_holds_a_bank(tmp_path: Path) -> None:
    root = _grouped(tmp_path / 'grouped')
    page = tmp_path / 'report.html'
    result = subprocess.run(
        [sys.executable, '-m', 'edi', 'report', str(root), '--include-all', '--output', str(page)],
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    assert result.returncode == 0, result.stderr[-500:]
    text = page.read_text(encoding='utf-8')
    assert text.count('experiments/pair.edi') >= len(OBSERVED)
    assert not any(f'experiments/{bank}.edi' in text for bank in OBSERVED)


CERIA = fixture_project('pd-xray-cwl_ceo2-round-robin')
LINKED = '20 100 10\n21 121 11\n22 144 12\n'


def _state(path: Path) -> object:
    return path.read_bytes() if path.is_file() else _tree(path) if path.is_dir() else None


@pytest.mark.parametrize(
    'kind', ['itself', 'archive', 'file', 'folder', 'empty', 'project', 'inside']
)
def test_calc_writes_only_into_a_new_folder(tmp_path: Path, kind: str) -> None:
    source = _project(tmp_path / 'one', ('east',), 'single')
    if kind == 'archive':
        command = ['export', str(source), '-o', str(tmp_path / 'one.zip')]
        subprocess.run([sys.executable, '-m', 'edi', *command], check=True, timeout=60)
        source = output = tmp_path / 'one.zip'
    elif kind == 'itself':
        output = source
    elif kind == 'file':
        output = tmp_path / 'notes.txt'
        output.write_text('kept\n')
    elif kind == 'folder':
        output = tmp_path / 'other'
        output.mkdir()
        (output / 'notes.txt').write_text('kept\n')
    elif kind == 'empty':
        output = tmp_path / 'other'
        output.mkdir()
    elif kind == 'project':
        output = _saved_as_loaded(source, tmp_path / 'other')
    else:
        output = source / 'kept'
    before = {path: _state(path) for path in (source, output)}
    result = _calc_into(source, output)
    assert result.returncode != 0
    assert '--output' in result.stderr
    assert {path: _state(path) for path in before} == before
    assert sorted(path.name for path in tmp_path.iterdir()) == sorted(
        {path.name for path in before if path.parent == tmp_path} | {'one'}
    )


def test_fit_output_writes_only_into_a_new_folder(tmp_path: Path) -> None:
    # The saved copy is the folder the fit writes into, so it is refused before anything runs.
    source = _project(tmp_path / 'one', ('east',), 'single')
    output = _saved_as_loaded(source, tmp_path / 'other')
    before = {path: _state(path) for path in (source, output)}
    assert cli.main(['fit', str(source), '--output', str(output)]) != 0
    assert {path: _state(path) for path in before} == before


def test_calc_output_in_new_folders_keeps_linked_data_readable(tmp_path: Path) -> None:
    # The measurement is a sibling of the project, and --output names folders that do not exist
    # yet: the copy must read it from where it is published, not from where it was prepared.
    folder = shutil.copytree(CERIA, tmp_path / 'source/linked')
    (tmp_path / 'source/standard.xye').write_text(LINKED)
    native = folder / 'experiments/standard.edi'
    setup = native.read_text().partition('\nloop_\n_data.two_theta\n')[0]
    native.write_text(f'{setup}\n_data_source.path ../standard.xye\n')
    output = tmp_path / 'runs/today/kept'
    result = _calc_into(folder, output)
    assert result.returncode == 0, result.stderr[-500:]
    reread = edi.Project.load(output).experiments['standard'].data
    assert list(reread.intensity_meas) == [100, 121, 144]
    assert sorted(path.name for path in (tmp_path / 'runs/today').iterdir()) == ['kept']


def test_calc_output_refuses_a_linked_measurement_replaced_while_it_ran(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    # The copy keeps the link: published after a replacement, its measured data would come from the
    # new file and its calculated series from the old one.
    folder = shutil.copytree(CERIA, tmp_path / 'source/linked')
    measurement = tmp_path / 'source/standard.xye'
    measurement.write_text(LINKED)
    native = folder / 'experiments/standard.edi'
    setup = native.read_text().partition('\nloop_\n_data.two_theta\n')[0]
    native.write_text(f'{setup}\n_data_source.path ../standard.xye\n')
    before = _tree(folder)
    original = cli._calc

    def calc(*arguments):
        # After calc's last look at the source, before it calculates.
        measurement.write_text(LINKED.replace('121', '125'))
        return original(*arguments)

    monkeypatch.setattr(cli, '_calc', calc)
    output = tmp_path / 'kept'
    assert cli.main(['calc', str(folder), '--output', str(output)]) != 0
    assert not output.exists()
    assert sorted(path.name for path in tmp_path.iterdir()) == ['source']
    assert _tree(folder) == before


def test_calc_output_refuses_a_linked_measurement_replaced_while_it_stages(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    # Replaced while the copy's documents are made, after the series were calculated: the copy is
    # checked as it is published, not only before it is written.
    folder = shutil.copytree(CERIA, tmp_path / 'source/linked')
    measurement = tmp_path / 'source/standard.xye'
    measurement.write_text(LINKED)
    native = folder / 'experiments/standard.edi'
    setup = native.read_text().partition('\nloop_\n_data.two_theta\n')[0]
    native.write_text(f'{setup}\n_data_source.path ../standard.xye\n')
    before = _tree(folder)
    original = edi._with_calculated_series

    def staged(*arguments):
        measurement.write_text(LINKED.replace('121', '125'))
        return original(*arguments)

    monkeypatch.setattr(edi, '_with_calculated_series', staged)
    output = tmp_path / 'kept'
    assert cli.main(['calc', str(folder), '--output', str(output)]) != 0
    assert not output.exists()
    assert sorted(path.name for path in tmp_path.iterdir()) == ['source']
    assert _tree(folder) == before


def test_calc_output_calculates_the_project_as_loaded(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    # A save writes a value without an s.u. to six significant digits and the saved project takes
    # it back; the model calc calculates must keep the eight digits it was given.
    source = shutil.copytree(CERIA, tmp_path / 'ceria')
    structure = source / 'structures/annealed.edi'
    structure.write_text(structure.read_text().replace('5.41153', '5.4115317'))
    seen = []
    original = cli._write_series

    def write_series(project, *rest):
        # After the calculation: the model it calculated.
        seen.append(project.structures['annealed'].cell.length_a.value)
        return original(project, *rest)

    monkeypatch.setattr(cli, '_write_series', write_series)
    assert cli.main(['calc', str(source), '--output', str(tmp_path / 'kept')]) == 0
    assert seen == [5.4115317]
    assert '_data_calc' in (tmp_path / 'kept/experiments/standard.edi').read_text()


@pytest.mark.parametrize('contents', [(), ('notes.txt',)])
def test_calc_refuses_an_output_made_while_it_ran(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, contents: tuple
) -> None:
    # Checked again as the copy is published: a folder made meanwhile is left as it is.
    source = _project(tmp_path / 'one', ('east',), 'single')
    output = tmp_path / 'kept'
    original = cli._write_series

    def write_series(*arguments):
        written = original(*arguments)
        output.mkdir()
        for name in contents:
            (output / name).write_text('kept\n')
        return written

    monkeypatch.setattr(cli, '_write_series', write_series)
    assert cli.main(['calc', str(source), '--output', str(output)]) != 0
    assert sorted(path.name for path in output.iterdir()) == list(contents)
    assert sorted(path.name for path in tmp_path.iterdir()) == ['kept', 'one']


def test_calc_refuses_a_source_changed_between_its_reads(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    source = _project(tmp_path / 'one', ('east',), 'single')
    original = edi.Project.load
    reads = []

    def load(path, *rest):
        reads.append(path)
        if len(reads) == 2:
            note = source / 'analysis/analysis.edi'
            note.write_text(note.read_text() + '# saved meanwhile\n')
        return original(path, *rest)

    monkeypatch.setattr(edi.Project, 'load', staticmethod(load))
    assert cli.main(['calc', str(source), '--output', str(tmp_path / 'kept')]) != 0
    assert sorted(path.name for path in tmp_path.iterdir()) == ['one']


@pytest.mark.parametrize('command', ['calc', 'fit'])
@pytest.mark.parametrize('form', ['single', 'mixed', 'archive'])
@pytest.mark.parametrize('kind', ['file', 'folder', 'empty', 'symlink'])
def test_every_output_that_exists_is_refused_alike(
    tmp_path: Path, command: str, form: str, kind: str
) -> None:
    # The same refusal and exit code whatever the project holds: a single crystal has no pattern
    # to keep, but an --output it could not use is still an error.
    source = shutil.copytree(SINGLE if form == 'single' else MIXED, tmp_path / 'source')
    if form == 'archive':
        archive = tmp_path / 'source.zip'
        cli.main(['export', str(source), '-o', str(archive)])
        source = archive
    output = tmp_path / 'kept'
    if kind == 'file':
        output.write_text('kept\n')
    elif kind == 'folder':
        output.mkdir()
        (output / 'notes.txt').write_text('kept\n')
    elif kind == 'empty':
        output.mkdir()
    else:
        output.symlink_to(tmp_path / 'elsewhere')
    before = {path: _state(path) for path in (source, output)}
    result = subprocess.run(
        [sys.executable, '-m', 'edi', command, str(source), '--output', str(output)],
        env={**os.environ, 'OMP_NUM_THREADS': '2'},
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    assert result.returncode != 0
    assert f'--output {output} already exists: give a new folder' in result.stderr
    assert {path: _state(path) for path in before} == before
    assert output.is_symlink() == (kind == 'symlink')


def _fit_that(monkeypatch: pytest.MonkeyPatch, during, code: int = 0) -> None:
    """Stand in for the fit itself: run `during(project)` and end with `code`.

    As the real one does, it hands the ended fit to `keep`, which saves the project; the result is
    that of a fit of another project.
    """
    with tempfile.TemporaryDirectory() as elsewhere:
        other = _project(Path(elsewhere) / 'other', ('east',), 'single')
        ended = edi.Project.load(other).analysis.fit()

    def run(project, *_, keep, **__):
        during(project)
        if code == 0:
            keep(ended)
        return code

    monkeypatch.setattr(cli, '_run_machine', run)
    monkeypatch.setattr(cli, '_run_human', run)


@pytest.mark.parametrize('arrival', ['file', 'empty', 'project'])
def test_fit_output_keeps_what_appears_while_it_runs(
    tmp_path: Path,
    monkeypatch: pytest.MonkeyPatch,
    capsys: pytest.CaptureFixture[str],
    arrival: str,
) -> None:
    source = _project(tmp_path / 'one', ('east',), 'single')
    output = tmp_path / 'run'
    fitted_background = 13.25
    working: list[Path] = []
    arrived: dict[Path, bytes] = {}

    def arrive(project) -> None:
        assert not output.exists(), 'A running fit must keep the requested output path absent'
        staged = Path(project.location)
        assert staged.parent == tmp_path and staged not in {source, output}, (
            'The fit must write to a private sibling of its requested output'
        )
        working.append(staged)
        project.experiments['east'].background_terms[0].coef.value = fitted_background
        if arrival == 'project':
            _saved_as_loaded(source, output)
        else:
            output.mkdir()
            if arrival == 'file':
                (output / 'check.txt').write_text('kept\n')
        arrived.update(_tree(output))

    _fit_that(monkeypatch, arrive)
    expected_before = _tree(source)
    result = cli.main(['fit', str(source), '--output', str(output)])
    assert result != 0, 'Fit must refuse to publish over a destination created during the run'
    assert len(working) == 1, 'The competing writer must run during the fit'
    (recovery,) = working
    assert set(tmp_path.iterdir()) == {source, output, recovery}, (
        'Publication refusal must leave the source, the competing output and the recovery copy'
    )
    assert _tree(source) == expected_before, 'Publication refusal must preserve the source bytes'
    assert output.is_dir() and _tree(output) == arrived, (
        'Publication refusal must preserve the competing destination and its bytes'
    )
    diagnostic = capsys.readouterr().err
    assert any(
        line.endswith(f'; this run is kept in {recovery}') for line in diagnostic.splitlines()
    ), 'Publication refusal must identify the actual recovery location'
    bank = edi.Project.load(recovery).experiments['east']
    assert bank.background_terms[0].coef.value == fitted_background, (
        'The reported recovery copy must reopen with the model from the final fit save'
    )


def test_fit_output_beside_a_recovery_folder_used_as_input(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch
) -> None:
    # A folder a save left as name.edi-save-previous opens as a project; fitting it into `name`
    # must not touch it.
    source = _project(tmp_path / 'run.edi-save-previous', ('east',), 'single')
    before = _tree(source)
    _fit_that(monkeypatch, lambda _: None)
    assert cli.main(['fit', str(source), '--output', str(tmp_path / 'run')]) == 0
    assert _tree(source) == before
    assert (tmp_path / 'run/project.edi').is_file()
    assert sorted(path.name for path in tmp_path.iterdir()) == ['run', 'run.edi-save-previous']


@pytest.mark.parametrize('code', [0, 1, 130])
def test_fit_output_appears_once_at_the_end_whatever_the_outcome(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, code: int
) -> None:
    # The copy saved before the fit is published at the end: fitted, failed or cancelled (a
    # cancelled scan resumes from it).
    source = _project(tmp_path / 'one', ('east',), 'single')
    output = tmp_path / 'run'

    def during(_) -> None:
        assert not output.exists()

    _fit_that(monkeypatch, during, code=code)
    assert cli.main(['fit', str(source), '--output', str(output)]) == code
    assert (output / 'project.edi').is_file()
    assert sorted(path.name for path in tmp_path.iterdir()) == ['one', 'run']


def _one_file(root: Path) -> Path:
    """The project of `root` saved as one NeXus file beside it."""
    file = root.with_suffix('.h5')
    edi.Project.load(root).save_as(file)
    return file


@pytest.mark.parametrize('report', ['human', 'machine'])
def test_fit_keeps_its_result_in_a_project_of_one_file(
    tmp_path: Path, capsys: pytest.CaptureFixture[str], report: str
) -> None:
    file = _one_file(_project(tmp_path / 'one', ('east',), 'single'))
    before = edi.Project.load(file).experiments['east'].background_terms[0].coef
    # Four observations of s.u. 1 and one constant: their mean, with the s.u. sqrt(chi2 / 3 / 4),
    # which the file keeps to two digits.
    mean = sum(OBSERVED['east']) / 4
    su = math.sqrt(sum((value - mean) ** 2 for value in OBSERVED['east']) / 3 / 4)
    assert before.value != mean and not before.uncertainty, 'The file starts from another value'
    capsys.readouterr()

    assert cli.main(['fit', str(file), '--report', report]) == 0
    printed = capsys.readouterr().out
    assert (f"Saving project to '{file}'" in printed.splitlines()) == (report == 'human'), (
        'The human report names the file it saves; the machine record stands alone'
    )
    kept = edi.Project.load(file)
    fitted = kept.experiments['east'].background_terms[0].coef
    assert fitted.value == pytest.approx(mean, abs=1e-9), 'The file holds the fitted value'
    assert fitted.uncertainty == pytest.approx(su, abs=0.05), 'The file holds its s.u.'
    folder = tmp_path / 'opened'
    kept.save_as(folder)
    analysis = (folder / 'analysis/analysis.edi').read_text()
    assert re.search(r'(?m)^_fit_result\.exit_reason\s+done$', analysis), (
        'The file holds how the fit ended'
    )
    assert [row['fit_result.success'] for row in _rows(folder, 'results.csv')] == ['True'], (
        "The file holds the fit's results table"
    )


def test_a_dry_fit_leaves_a_project_of_one_file_alone(tmp_path: Path) -> None:
    file = _one_file(_project(tmp_path / 'one', ('east',), 'single'))
    before = file.read_bytes()
    assert cli.main(['fit', str(file), '--dry']) == 0
    assert file.read_bytes() == before


def test_two_calcs_into_one_output_leave_one_whole_project(tmp_path: Path) -> None:
    source = _project(tmp_path / 'one', ('east',), 'single')
    output = tmp_path / 'kept'
    command = [sys.executable, '-m', 'edi', 'calc', str(source), '--output', str(output)]
    runs = [
        subprocess.Popen(
            command,
            env={**os.environ, 'OMP_NUM_THREADS': '1'},
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
        )
        for _ in range(2)
    ]
    results = [(run.wait(timeout=60), run.stderr.read()) for run in runs]
    codes = sorted(code for code, _ in results)
    assert codes[0] == 0
    assert codes[1] != 0
    assert any(f'--output {output} already exists' in error for _, error in results)
    assert edi.Project.load(output).experiments['east'].data is not None
    assert '_data_calc' in (output / 'experiments/east.edi').read_text()
    assert sorted(path.name for path in tmp_path.iterdir()) == ['kept', 'one']


def test_export_to_a_bare_file_name_writes_it_in_the_working_folder(tmp_path: Path) -> None:
    # Lessons 1.2 and 3.13 write `edi export sim -o name.zip`: the output has no folder part.
    _project(tmp_path / 'one', ('east',), 'single')
    result = subprocess.run(
        [sys.executable, '-m', 'edi', 'export', 'one', '-o', 'one.zip'],
        cwd=tmp_path,
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )
    assert result.returncode == 0, result.stderr[-500:]
    assert edi.Project.load(tmp_path / 'one.zip').experiments['east'].data is not None
    assert sorted(path.name for path in tmp_path.iterdir()) == ['one', 'one.zip']


# A staged fit of independent experiments reports one pooled figure from its start to its result.
# Every expected value below is the sum of the experiments' own weighted residuals over the sum of
# their own degrees of freedom: the points each one uses, less the parameters named here that its
# fit varies.


def _all_fixed(root: Path) -> edi.Project:
    project = edi.Project.load(str(root))
    for parameter in project.free_parameters:
        parameter.free = False
    return project


def _misfit(experiment) -> tuple[float, int]:
    """The weighted sum of squares of measured less calculated, and how many points it has."""
    data = experiment.data or experiment.refln
    status = getattr(data, 'calc_status', None) or ['incl'] * len(data.intensity_meas)
    rows = [
        ((measured - calculated) / su) ** 2
        for measured, su, calculated, used in zip(
            data.intensity_meas, data.intensity_meas_su, data.intensity_calc, status, strict=True
        )
        if used == 'incl'
    ]
    return float(sum(rows)), len(rows)


def _first_stage(report: dict) -> dict:
    return next(stage for stage in report['stages'] if stage['status'] != 'skipped')


def _runs(records: list[tuple[int, float]]) -> list[list[float]]:
    """The reduced chi-squares of each fit in turn: every fit counts its iterations from one."""
    runs: list[list[float]] = []
    previous = None
    for iteration, reduced in records:
        if previous is None or iteration <= previous:
            runs.append([])
        runs[-1].append(reduced)
        previous = iteration
    return runs


@pytest.fixture
def powders(tmp_path: Path) -> edi.Project:
    """The PbSO4 example, the laboratory pattern with a structure of its own: each fits alone."""
    root = tmp_path / 'project'
    shutil.copytree(fixture_project('pd-neut-xray-cwl_pbso4-d1a-lab'), root)
    structure = (root / 'structures/pbso4.edi').read_text(encoding='utf-8')
    (root / 'structures/pbso4_lab.edi').write_text(
        structure.replace('data_pbso4', 'data_pbso4_lab'), encoding='utf-8'
    )
    lab = root / 'experiments/lab.edi'
    lab.write_text(
        lab.read_text(encoding='utf-8').replace('\npbso4 ', '\npbso4_lab '), encoding='utf-8'
    )
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type independent\n', encoding='utf-8'
    )
    return _all_fixed(root)


def test_a_fit_of_one_cell_per_pattern_starts_from_all_of_them(powders):
    for experiment in powders.experiments:
        experiment.excluded_regions.create(id='cut', start=70, end=165)
    powders.calculate()
    misfits = [_misfit(experiment) for experiment in powders.experiments]
    # Each pattern's scale and its structure's first cell length.
    freed = [
        'experiments[d1a].linked_structures[pbso4].scale',
        'experiments[lab].linked_structures[pbso4_lab].scale',
        'structures[pbso4].cell.length_a',
        'structures[pbso4_lab].cell.length_a',
    ]
    report = powders.fit_sequence(givens={'subset': freed})
    first = _first_stage(report)
    assert first['status'] == 'accepted', first['reason']
    assert sorted(first['accepted']) == freed
    degrees = [points - 2 for _, points in misfits]
    pooled = sum(residual for residual, _ in misfits) / sum(degrees)
    alone = [residual / own for (residual, _), own in zip(misfits, degrees, strict=True)]
    assert all(abs(one - pooled) > 0.01 * pooled for one in alone), 'The starts are told apart'
    assert first['chi_square_before'] == pytest.approx(pooled, rel=1e-9)


def test_the_start_of_a_fit_counts_a_held_pattern(powders):
    powders.calculate()
    (first_sum, first_points), (held_sum, held_points) = map(_misfit, powders.experiments)
    freed = [
        'experiments[d1a].linked_structures[pbso4].scale',
        'structures[pbso4].cell.length_a',
    ]
    stage = _first_stage(powders.fit_sequence(givens={'subset': freed}))
    assert stage['status'] == 'accepted', stage['reason']
    assert stage['chi_square_before'] == pytest.approx(
        (first_sum + held_sum) / (first_points - 2 + held_points), rel=1e-9
    )


def _banks(root: Path, observed: dict[str, tuple[int, ...]]) -> Path:
    """Banks fitted alone, each with its own crystal and one constant, which starts at five."""
    root.mkdir()
    runpy.run_path(str(FIXTURE))['_write_project'](root, observed)
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type independent\n'
    )
    crystal = root / 'structures/crystal.edi'
    for bank in observed:
        own = crystal.read_text().replace('data_crystal', f'data_{bank}_crystal')
        (root / f'structures/{bank}_crystal.edi').write_text(own)
        path = root / f'experiments/{bank}.edi'
        path.write_text(path.read_text().replace('\ncrystal 1\n', f'\n{bank}_crystal 1\n'))
    crystal.unlink()
    return root


def _squares(values: tuple[int, ...], about: float) -> float:
    return sum((value - about) ** 2 for value in values)


@pytest.mark.parametrize('flat', ['a_flat', 'z_flat'])
def test_an_exact_bank_keeps_its_place_in_the_pool(tmp_path: Path, flat: str) -> None:
    # A bank's start and end are the squares about five and about its mean. The first fit frees the
    # constant of each other bank, one bank after the other: a bank not yet fitted stands at its
    # start. The flat bank measures only fives and keeps its constant, so it is pooled with no
    # residual.
    observed = {**OBSERVED, flat: (5, 5, 5, 5)}
    root = _banks(tmp_path / 'exact', observed)
    path = root / f'experiments/{flat}.edi'
    path.write_text(path.read_text().replace('\nc0 0 5()\n', '\nc0 0 5\n'))
    project = edi.Project.load(str(root))
    banks = sorted(observed)
    assert [one.name for one in project.experiments] == banks
    records = []
    report = project.fit_sequence(
        on_iteration=lambda one: records.append((one.reduced_chi_square, one.rwp))
    )
    starts = {bank: _squares(observed[bank], 5) for bank in banks}
    ends = {bank: _squares(observed[bank], sum(observed[bank]) / 4) for bank in banks}
    assert starts[flat] == ends[flat] == 0.0
    fitted = [bank for bank in banks if bank != flat]
    stages = [stage for stage in report['stages'] if stage['status'] != 'skipped']
    assert [stage['status'] for stage in stages] == ['accepted'], stages
    degrees = 3 * 4 - len(fitted)
    assert stages[0]['chi_square_before'] == pytest.approx(
        sum(starts.values()) / degrees, rel=1e-9
    )
    assert stages[0]['chi_square_after'] == pytest.approx(sum(ends.values()) / degrees, rel=1e-9)
    # Every Rwp divides by the squares of all three banks, the flat one's included.
    squares = sum(_squares(values, 0) for values in observed.values())
    assert records[0][1] == pytest.approx(
        math.sqrt((ends[fitted[0]] + starts[fitted[1]]) / squares), rel=1e-9
    )
    rwp = math.sqrt(sum(ends.values()) / squares)
    assert records[-1] == pytest.approx((sum(ends.values()) / (3 * 4 - 2), rwp), rel=1e-9)
    assert report['rwp'] == pytest.approx(rwp, rel=1e-9)
    assert f'Rwp {100 * rwp:.2f} %' in report['table']


def _constrained_scale(root: Path) -> None:
    """West's scale follows its crystal's cell, so a fit cannot vary it. Both start at the same."""
    with (root / 'analysis/analysis.edi').open('a') as file:
        file.write(
            'loop_\n_alias.id\n_alias.parameter_unique_name\n'
            'west_scale west.linked_structure.west_crystal.scale\n'
            'west_a west_crystal.cell.length_a\n'
            'loop_\n_constraint.id\n_constraint.expression\nheld "west_scale = west_a / 3"\n'
        )


def _due_estimate(root: Path) -> None:
    path = root / 'experiments/west.edi'
    origin = '_background.origin 5001\n'
    path.write_text(path.read_text().replace(origin, origin + '_background_estimate.mode auto\n'))


@pytest.mark.parametrize('followed', [False, True])
@pytest.mark.parametrize('change', [_constrained_scale, _due_estimate])
def test_a_bank_with_nothing_free_counts_as_it_stands(tmp_path: Path, change, followed) -> None:
    root = _banks(tmp_path / 'held', {**OBSERVED, 'zone': (40, 40, 60, 60)})
    change(root)
    project = edi.Project.load(str(root))
    report = project.fit_sequence(
        scope={'experiments': ['east', 'west']},  # zone is left out of every figure
        givens={'subset': ['experiments[east].background[c0].coef']},
        on_iteration=(lambda _: None) if followed else None,
    )
    (stage,) = [stage for stage in report['stages'] if stage['status'] != 'skipped']
    assert stage['status'] == 'accepted', stage['reason']
    held = _squares(OBSERVED['west'], 5)
    end = _squares(OBSERVED['east'], 10) + held
    assert stage['chi_square_before'] == pytest.approx(
        (_squares(OBSERVED['east'], 5) + held) / (2 * 4 - 1), rel=1e-9
    )
    assert stage['chi_square_after'] == pytest.approx(end / (2 * 4 - 1), rel=1e-9)
    squares = _squares(OBSERVED['east'], 0) + _squares(OBSERVED['west'], 0)
    assert report['rwp'] == pytest.approx(math.sqrt(end / squares), rel=1e-9)
    west = next(one for one in project.experiments if one.name == 'west')
    # The record and the pattern left beside it describe one model.
    assert [term.coef.value for term in west.background_terms] == [5]
    assert list(west.data.intensity_calc) == pytest.approx([5] * 4)


def test_an_independent_fit_estimates_only_the_background_it_fits(powders):
    fitted, held = powders.experiments
    for experiment in (fitted, held):
        experiment.background_estimate.mode = 'auto'
    powders.calculate()
    for experiment in (fitted, held):
        experiment.excluded_regions.create(id='due', start=80, end=100)
    next(iter(fitted.linked_structures)).scale.free = True
    points = [
        [(one.position, one.intensity.value) for one in e.background] for e in (fitted, held)
    ]
    held_terms = [term.coef.value for term in held.background_terms]
    result = powders.fit_independent()
    after = [[(one.position, one.intensity.value) for one in e.background] for e in (fitted, held)]
    assert after[1] == points[1], 'The held pattern keeps its unestimated background points'
    assert [term.coef.value for term in held.background_terms] == held_terms, (
        'Pooling the held pattern leaves its background coefficients as they were'
    )
    assert after[0] != points[0], 'The fitted pattern has its new estimate'
    residual, count = _misfit(fitted)
    held_residual, held_count = _misfit(held)
    # The held pattern adds its points and misfit as its model stands (ADR-0081, decision 3),
    # but only the fitted scale is free.
    pooled = (residual + held_residual) / (count + held_count - 1)
    assert result.reduced_chi_square == pytest.approx(pooled, rel=1e-9), (
        'The independent record counts both measured experiments and subtracts one fitted scale'
    )
    curve = list(held.data.intensity_calc)
    powders.calculate()  # now the held pattern's estimate runs
    assert [term.coef.value for term in held.background_terms] != held_terms, (
        'A later explicit calculation still updates the held background'
    )
    assert list(held.data.intensity_calc) != curve
    assert _misfit(fitted) == pytest.approx((residual, count), rel=1e-9)


@pytest.fixture
def settled(tmp_path: Path) -> edi.Project:
    """A Le Bail pattern whose fit settles intensities after its last iteration, then another."""
    root = tmp_path / 'project'
    shutil.copytree(fixture_project('pd-neut-cwl_lbco-hrpt_le-bail'), root)
    other = fixture_project('pd-neut-xray-cwl_pbso4-d1a-lab')
    shutil.copy(other / 'structures/pbso4.edi', root / 'structures')
    shutil.copy(other / 'experiments/lab.edi', root / 'experiments')
    (root / 'analysis').mkdir(exist_ok=True)
    (root / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type independent\n', encoding='utf-8'
    )
    project = _all_fixed(root)
    first, second = project.experiments
    assert (first.name, second.name) == ('hrpt', 'lab')
    first.excluded_regions.create(id='cut', start=70.2, end=170)
    second.excluded_regions.create(id='cut', start=40, end=165)
    next(one for one in project.structures if one.name != 'pbso4').cell.length_a.value *= 1.001
    first.instrument.calib_twotheta_offset.value = -0.05
    return project


def test_a_finished_pattern_counts_as_it_ended(settled, tmp_path):
    freed = [
        'experiments[hrpt].instrument.calib_twotheta_offset',
        'experiments[lab].instrument.calib_twotheta_offset',
    ]
    settled.save_as(str(tmp_path / 'plain'))
    records = []

    def keep(record) -> None:
        records.append((record.iteration, record.reduced_chi_square))

    report = settled.fit_sequence(givens={'subset': freed}, on_iteration=keep)
    assert _first_stage(report)['status'] == 'accepted', _first_stage(report)['reason']
    staged = _runs(records)

    # The same two fits apart from the sequence, each reporting its own figures.
    plain = edi.Project.load(str(tmp_path / 'plain'))
    for experiment in plain.experiments:
        experiment.instrument.calib_twotheta_offset.free = True
    records.clear()
    starts = []
    plain.fit_independent(
        on_iteration=keep, on_start=lambda start: starts.append(start.pre_fit.reduced_chi_square)
    )
    plain.calculate()
    first, second = _runs(records)
    (ended, points), (_, others) = (_misfit(experiment) for experiment in plain.experiments)
    one, two = points - 1, others - 1  # an offset each
    assert abs(first[-1] - ended / one) > 1e-7 * first[-1], (
        'The end differs from the last iteration'
    )
    assert [len(run) for run in staged[:2]] == [len(first), len(second)]
    assert staged[0] == pytest.approx(
        [(own * one + starts[1] * two) / (one + two) for own in first], rel=1e-10
    ), 'The second pattern stands at its start while the first is fitted'
    assert staged[1] == pytest.approx(
        [(ended + own * two) / (one + two) for own in second], rel=1e-10
    ), 'The first pattern stands at its end while the second is fitted'
