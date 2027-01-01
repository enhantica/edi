# SPDX-License-Identifier: BSD-3-Clause
"""`edi calc` of measured data linked from a data collection (ADR-0130).

Calc writes the calculated series into each experiment document (ADR-0137) and nothing but that
series (ADR-0040). So a project that links its measured data must end like its twin that holds the
same data itself: the same numbers, added to its own documents, and every other byte unchanged.
"""

import hashlib
import json
import shutil
import subprocess
from pathlib import Path

import pytest
from edi import __main__ as cli

from tests.conftest import crysta_reference_prefix
from tests.fixtures.fit_quality.joint_fit_record_repro import _write_project  # noqa: PLC2701

PROJECTS = Path(__file__).resolve().parents[2] / 'fixtures/projects'
OBSERVED = {'east': (8, 12, 17, 23), 'west': (9, 14, 16, 21)}
GRID = tuple(range(5001, 5005))
MARK = '# --- calculated series'


def snapshot(folder):
    """Every file below `folder`, by its bytes."""
    return {
        path.relative_to(folder).as_posix(): path.read_bytes()
        for path in folder.rglob('*')
        if path.is_file()
    }


def publish(folder, entry, sources):
    """Put files into the test's own collection; the tags that link them (ADR-0130 points 2, 3)."""
    target = folder / 'collection/data' / entry
    target.mkdir(parents=True)
    files = []
    for source in sorted(sources, key=lambda path: path.name.encode()):
        data = source.read_bytes()
        (target / source.name).write_bytes(data)
        files.append({
            'path': f'data/{entry}/{source.name}',
            'format': source.suffix[1:],
            'sha256': hashlib.sha256(data).hexdigest(),
            'bytes': len(data),
        })
    (folder / 'collection/index.json').write_text(
        json.dumps({
            'schema': 'edi-data-index/1',
            'entries': [{'id': entry, 'kind': 'data', 'files': files}],
        })
    )
    if len(files) == 1:
        digest = files[0]['sha256']
    else:
        names = ''.join(f'{file["path"].rsplit("/")[-1]}\t{file["sha256"]}\n' for file in files)
        digest = hashlib.sha256(names.encode()).hexdigest()
    tags = {
        'collection_id': entry,
        'digest': digest,
        'bytes': sum(file['bytes'] for file in files),
    }
    if len(files) > 1:
        tags['file_count'] = len(files)
    return ''.join(f'_data_source.{tag} {value}\n' for tag, value in tags.items())


def powder(folder, names, linked):
    """A small pattern in each of `names`; those in `linked` keep their data in the collection."""
    project = folder / 'project'
    project.mkdir(parents=True)
    _write_project(project, {name: OBSERVED[name] for name in names})
    for name in names:
        document = project / f'experiments/{name}.edi'
        # A background that rises: each point has an intensity of its own.
        document.write_text(
            document.read_text().replace('c0 0 5()', 'c0 0 5\nc1 1 5000'), encoding='utf-8'
        )
        if name in linked:
            data = folder / f'{name}.xye'
            rows = zip(GRID, OBSERVED[name], strict=True)
            data.write_text(''.join(f'{x} {y} 1\n' for x, y in rows))
            head, _, _ = document.read_text().partition('loop_\n_data.time_of_flight\n')
            tags = publish(folder, f'{name}-data', [data])
            data.unlink()
            document.write_text(f'{head}_data_source.file_name {name}.xye\n{tags}')
    return project


def cosio_scan(folder, *, linked, named=True):
    """Three CoSiO files of a temperature scan, its start file `named` or left to be the first."""
    project = folder / 'project'
    shutil.copytree(PROJECTS / 'pd-neut-cwl_cosio-d20_scan-3f/project', project)
    document = project / 'experiments/d20.edi'
    head, loop, _ = document.read_text(encoding='utf-8').partition('loop_\n_data.two_theta\n')
    assert loop, 'The example holds its measured rows as expected'
    files = sorted((project / 'experiments/d20_scan').iterdir())
    if named:
        analysis = project / 'analysis/analysis.edi'
        line = '_sequential_fit.reverse false\n'
        text = analysis.read_text(encoding='utf-8')
        assert line in text, 'The example states the order of its scan'
        start = f'{line}_sequential_fit.template_file {files[0].name}\n'
        analysis.write_text(text.replace(line, start), encoding='utf-8')
    if linked:
        tags = publish(folder, 'cosio-three', files)
        shutil.rmtree(project / 'experiments/d20_scan')
        head += f'_data_source.file_name {files[0].name}\n{tags}'
        document.write_text(head, encoding='utf-8')
    else:
        # The measured columns alone, read from the same file as the linked template's.
        rows = [line.split() for line in files[0].read_text().splitlines() if line[:1] != '!']
        rows = [row for row in rows if len(row) == 3]
        columns = ''.join(
            f'_data.{name}\n' for name in ('two_theta', 'intensity_meas', 'intensity_meas_su')
        )
        body = ''.join(' '.join(row) + '\n' for row in rows)
        document.write_text(f'{head}loop_\n{columns}{body}', encoding='utf-8')
    return project


def wish_scan(folder):
    """The published Y2CuGaMn4O12 scan: one bank's pattern is linked, the other three are held."""
    example = PROJECTS / 'pd-neut-tof_y2cugamn4o12-wish_scan-32p'
    project = folder / 'project'
    shutil.copytree(example / 'project', project)
    document = project / 'experiments/wish.edi'
    # Two temperatures of its 32: a calc reads the template's alone.
    chosen = [file for run in (45350, 45351) for file in (example / 'scan').glob(f'{run}-*.xye')]
    tags = publish(folder, 'wish-files', chosen)
    lines = [
        line
        for line in document.read_text(encoding='utf-8').splitlines(keepends=True)
        if not line.startswith(('_data_source.', '# '))
        or line.startswith('_data_source.file_name ')
    ]
    at = next(i for i, line in enumerate(lines) if line.startswith('_data_source.file_name '))
    lines.insert(at + 1, tags)
    document.write_text(''.join(lines), encoding='utf-8')
    return project


@pytest.fixture
def calc(tmp_path, monkeypatch, capsys):
    """Run calc with the test's own collection and cache; its record without the time it took."""
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))

    def run(project, *options):
        monkeypatch.setenv('EDI_COLLECTION', str(project.parent / 'collection'))
        code = cli.main(['calc', str(project), *map(str, options)])
        report = capsys.readouterr()
        assert code == 0, f'Calc of this project ends without an error: {report.err}'
        return [line for line in report.out.splitlines() if not line.startswith('elapsed_ms=')]

    return run


def series(text):
    """The calculated part calc added to a document."""
    _, mark, added = text.partition(MARK)
    assert mark, 'The document holds a calculated series'
    return mark + added


def expected_rows():
    # No peak lies on this grid, so the pattern is its background: the sum of
    # coef * (x / origin - 1) ** order, with the origin at the first point.
    return [(x, 5 + 5000 * (x / GRID[0] - 1)) for x in GRID]


@pytest.mark.parametrize(
    ('names', 'linked'),
    [(('east',), ('east',)), (('east', 'west'), ('east',)), (('east', 'west'), ('west',))],
    ids=['linked-alone', 'linked-first', 'linked-last'],
)
def test_linked_patterns_calculate_as_held_ones(tmp_path, calc, names, linked):
    held = powder(tmp_path / 'held', names, ())
    project = powder(tmp_path / 'linked', names, linked)
    before, collection = snapshot(project), snapshot(project.parent / 'collection')
    record = calc(held)
    assert calc(project) == record, 'Linked and held data give the same number of points and sum'
    after = snapshot(project)
    documents = {f'experiments/{name}.edi' for name in names}
    assert {name for name in after if after[name] != before.get(name)} == documents, (
        'Calc changes the experiment documents and no other file of the project'
    )
    for name in sorted(documents):
        text = after[name].decode()
        assert text.startswith(before[name].decode()), 'What the document held stays as it was'
        assert series(text) == series((held / name).read_text()), (
            'The linked pattern gets the series of its held twin'
        )
    assert snapshot(project.parent / 'collection') == collection, (
        'The linked data files keep every byte'
    )


@pytest.mark.parametrize('named', [True, False], ids=['start-file-named', 'first-file'])
def test_a_linked_scan_calculates_its_template_as_a_held_scan(tmp_path, calc, named):
    # Without a named start file a scan starts from the first file of its listing (ADR-0034).
    held = cosio_scan(tmp_path / 'held', linked=False, named=named)
    project = cosio_scan(tmp_path / 'linked', linked=True, named=named)
    before, collection = snapshot(project), snapshot(project.parent / 'collection')
    record = calc(held)
    assert calc(project) == record, 'A linked scan and a held one report the same calculation'
    after = snapshot(project)
    name = 'experiments/d20.edi'
    assert {path for path in after if after[path] != before.get(path)} == {name}, (
        'Calc changes the template document and no other file of the scan'
    )
    assert after[name].startswith(before[name]), 'The template keeps its text and its link'
    assert series(after[name].decode()) == series((held / name).read_text()), (
        'The linked template gets the series of its held twin'
    )
    assert snapshot(project.parent / 'collection') == collection, (
        'The linked scan files keep every byte'
    )


def test_a_linked_scan_calculates_what_the_compiled_engine_does(tmp_path, calc):
    """The engine reads no collection, so it gets the twin that holds the same rows."""
    held = cosio_scan(tmp_path / 'held', linked=False)
    project = cosio_scan(tmp_path / 'linked', linked=True)
    engine = crysta_reference_prefix() / 'bin/crysta'
    ran = subprocess.run(
        [engine, held, 'calc'], capture_output=True, text=True, check=False, timeout=20
    )
    assert ran.returncode == 0, f'The compiled engine calculates the held scan: {ran.stderr}'
    calc(project)
    name = 'experiments/d20.edi'
    assert series((project / name).read_text()) == series((held / name).read_text()), (
        'Python calc of the linked scan writes the series the compiled engine writes'
    )


def test_a_published_scan_with_one_linked_bank_calculates(tmp_path, calc):
    project = wish_scan(tmp_path / 'linked')
    before, collection = snapshot(project), snapshot(project.parent / 'collection')
    record = calc(project)
    after = snapshot(project)
    name = 'experiments/wish.edi'
    assert {path for path in after if after[path] != before.get(path)} == {name}, (
        'Calc changes the one experiment document of the four banks'
    )
    blocks = after[name].decode().split('\ndata_')
    assert [block.partition('\n')[0].removeprefix('data_') for block in blocks] == [
        'wish_2_9',
        'wish_3_8',
        'wish_4_7',
        'wish_5_6',
    ], 'The four banks keep their order'
    counts = [
        len(
            series(block)
            .split('_data_calc.intensity_calc\n')[1]
            .split('\n\n')[0]
            .strip()
            .splitlines()
        )
        for block in blocks
    ]
    points = int(next(line for line in record if line.startswith('n_points=')).split('=')[1])
    assert sum(counts) == points and min(counts) > 0, 'Every bank holds its calculated points'
    linked = next(iter((project.parent / 'collection/data/wish-files').glob('45350-2_9raw.xye')))
    rows = [
        line for line in linked.read_text().splitlines() if line[:1].isdigit() or line[:1] == ' '
    ]
    assert counts[0] == len(rows), 'The linked bank is calculated at the points of its own file'
    kept = ''.join(block.partition(MARK)[0].rstrip() + '\n' for block in blocks)
    assert kept.split() == before[name].decode().replace('\ndata_', '\n').split(), (
        'The four banks keep their text beside the new series'
    )
    assert snapshot(project.parent / 'collection') == collection, (
        'The linked scan files keep every byte'
    )


def test_a_second_calc_of_linked_data_replaces_the_series(tmp_path, calc):
    project = powder(tmp_path, ('east',), ('east',))
    first = calc(project)
    once = snapshot(project)
    assert calc(project) == first, 'A second calc reports the same calculation'
    assert snapshot(project) == once, 'The new series takes the place of the earlier one'
    rows = (
        series((project / 'experiments/east.edi').read_text()).strip().splitlines()[-len(GRID) :]
    )
    found = [tuple(map(float, row.split()[1:])) for row in rows]
    assert found == [pytest.approx(row, abs=1e-6) for row in expected_rows()], (
        'The series is the background of a pattern without peaks'
    )


def test_a_dry_calc_of_linked_data_writes_nothing(tmp_path, calc):
    project = powder(tmp_path, ('east',), ('east',))
    before = snapshot(project), snapshot(tmp_path / 'collection')
    assert f'n_points={len(GRID)}' in calc(project, '--dry'), 'A dry calc reports every point'
    assert (snapshot(project), snapshot(tmp_path / 'collection')) == before, (
        'A dry calc leaves the project and its linked data as they were'
    )


def test_calc_output_keeps_the_link_and_holds_the_series(tmp_path, calc):
    project = powder(tmp_path, ('east',), ('east',))
    before = snapshot(project), snapshot(tmp_path / 'collection')
    output = tmp_path / 'calculated'
    calc(project, '--output', output)
    assert (snapshot(project), snapshot(tmp_path / 'collection')) == before, (
        'Calc into a new folder leaves the project and its linked data as they were'
    )
    text = (output / 'experiments/east.edi').read_text()
    rows = series(text).strip().splitlines()[-len(GRID) :]
    assert [float(row.split()[1]) for row in rows] == list(GRID), (
        'The new project holds a calculated value at every linked point'
    )
    assert (
        '_data_source.collection_id east-data\n' in text and '_data.intensity_meas' not in text
    ), 'The new project links the measured data as the first one does'


def test_a_second_calc_of_a_linked_scan_changes_nothing(tmp_path, calc):
    project = cosio_scan(tmp_path, linked=True)
    first = calc(project)
    once = snapshot(project)
    assert calc(project) == first, 'A second calc of the scan reports the same calculation'
    assert snapshot(project) == once, 'The new series takes the place of the earlier one'


def test_calc_output_of_a_linked_scan_keeps_its_link(tmp_path, calc):
    held = cosio_scan(tmp_path / 'held', linked=False)
    project = cosio_scan(tmp_path / 'linked', linked=True)
    calc(held)
    before = snapshot(project.parent)
    output = tmp_path / 'calculated'
    calc(project, '--output', output)
    assert snapshot(project.parent) == before, (
        'Calc into a new folder leaves the scan and its linked files as they were'
    )
    name = 'experiments/d20.edi'
    text = (output / name).read_text()
    assert rows_of(text) == rows_of((held / name).read_text()), (
        'The new project holds the series of the held twin'
    )
    assert '_data_source.collection_id cosio-three\n' in text, (
        'The new project links the scan files as the first one does'
    )
    assert '_data.intensity_meas' not in text, 'The new project holds no copy of the linked rows'


def rows_of(text):
    """The rows of the calculated series; an excluded point has no value."""
    return [row.split() for row in series(text).splitlines() if row[:1].isdigit()]


EARLIER = (
    '# --- calculated series (crysta calc; regenerated on every run) ---\n'
    'loop_\n_data_calc.point_id\n_data_calc.x\n_data_calc.intensity_calc\n'
    '1 5001 41\n2 5002 42\n'
)


@pytest.mark.parametrize('options', [(), ('--output',)], ids=['in-place', 'output'])
@pytest.mark.parametrize('fault', ['missing', 'changed'])
@pytest.mark.parametrize('kind', ['pattern', 'mixed', 'scan'])
def test_calc_refuses_linked_data_it_cannot_prove(
    tmp_path, monkeypatch, capsys, kind, fault, options
):
    """A link names its data by their SHA-256 (ADR-0130), so other bytes are not that data."""
    root = tmp_path / 'linked'
    if kind == 'scan':
        project = cosio_scan(root, linked=True)
    else:
        project = powder(root, ('east', 'west') if kind == 'mixed' else ('east',), ('east',))
    for document in (project / 'experiments').glob('*.edi'):
        # An earlier calc left a series: numbers no calculation here gives.
        text = document.read_text(encoding='utf-8')
        document.write_text(text + ('' if text.endswith('\n') else '\n') + EARLIER)
    data = min((root / 'collection/data').rglob('*.*'))
    if fault == 'missing':
        data.unlink()
    else:
        was = data.read_bytes()
        data.write_bytes(was.translate(bytes.maketrans(b'12345678', b'23456789')))
        assert data.stat().st_size == len(was) and data.read_bytes() != was, (
            'The changed file has the same size and other numbers'
        )
    before = snapshot(root)
    output = tmp_path / 'calculated'
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
    monkeypatch.setenv('EDI_COLLECTION', str(root / 'collection'))
    given = [*options, str(output)] if options else []
    code = cli.main(['calc', str(project), *given])
    report = capsys.readouterr()
    assert code != 0, 'Calc refuses data that are not there or are not the linked ones'
    assert report.err.strip(), 'Calc says why it refuses'
    assert 'record=calc' not in report.out, 'A refused calc reports no calculation'
    assert snapshot(root) == before, (
        'A refused calc leaves every document as it was, an earlier series included'
    )
    assert not output.exists(), 'A refused calc leaves no new folder'
