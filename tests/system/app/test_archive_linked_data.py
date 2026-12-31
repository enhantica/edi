# SPDX-License-Identifier: BSD-3-Clause
"""Open and repair measured links from the location of their desktop archive."""

import hashlib
import json
import os
import shutil
import subprocess

import pytest

from tests.integration.app.test_e04_t1_projects import APP_TESTS, ROOT, runner

FIXTURES = ROOT / 'tests/fixtures'
POWDER_POINTS = [[40, 17.5, 0.7], [44, 9.2, 1.3], [48, 4.5, 2.25]]


def inputs(path, specimen):
    project, links = path / 'original', path / 'links'
    if specimen == 'scan':
        shutil.copytree(FIXTURES / 'excluded_display/cw-scan', project)
        shutil.move(project / 'experiments/scan', links)
        analysis = project / 'analysis/analysis.edi'
        analysis.write_text(analysis.read_text().replace('experiments/scan', '../links'))
        rows = (links / '0.xy').read_text().splitlines()[1:4]
        points = [list(map(float, row.split())) for row in rows]
        return project, links, points, len(list(links.glob('*.xy')))

    shutil.copytree(FIXTURES / 'loop_parameter_ids/line-segment', project)
    links.mkdir()
    data = links / 'measured.dat'
    data.write_text(''.join(f'{x} {y} {su}\n' for x, y, su in POWDER_POINTS))
    experiment = project / 'experiments/bank.edi'
    header = experiment.read_text().split('loop_\n_data.two_theta', 1)[0]
    experiment.write_text(
        header + "_data_source.file_name measured.dat\n_data_source.path '../links/measured.dat'\n"
    )
    return project, data, POWDER_POINTS, 1


def inventory(path):
    return {
        entry: hashlib.sha256(entry.read_bytes()).digest()
        for entry in path.rglob('*')
        if entry.is_file()
    }


def qt_phase(path, phase, **entry):
    case = path / f'tst_{phase}.qml'
    entry['phase'] = phase
    case.write_text('import QtQuick\nArchiveLinkedData { entry: ' + json.dumps(entry) + ' }\n')
    shutil.copyfile(APP_TESTS / 'ArchiveLinkedData.qml', path / 'ArchiveLinkedData.qml')
    run = subprocess.run(
        [str(runner()), '-input', str(case), '-o', '-,txt'],
        cwd=ROOT,
        env={
            **os.environ,
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
            'QT_NO_NATIVE_DIALOGS': '1',
            'XDG_CONFIG_HOME': str(path / 'config'),
            'XDG_DATA_HOME': str(path / 'data'),
            'XDG_CACHE_HOME': str(path / 'cache'),
        },
        capture_output=True,
        text=True,
        check=False,
        timeout=45,
    )
    passed = 'PASS   : edi_app::ArchiveLinkedData::test_linkedArchive()'
    assert run.returncode == 0 and passed in run.stdout, (
        f'The native archive {phase} must finish every project and data assertion:\n'
        + run.stdout
        + run.stderr
    )
    return run.stdout


def archive_entry(project, data, points, datasets, specimen, suffix):
    return {
        'project': project.as_uri(),
        'data': data.as_uri(),
        'points': points,
        'datasets': datasets,
        'scan': specimen == 'scan',
        'hdf5': suffix == 'h5',
    }


@pytest.fixture(scope='module')
def beside_archives(request, tmp_path_factory):
    selected = {
        (params['specimen'], params['suffix'])
        for item in request.session.items
        if item.module is request.module
        and (callspec := getattr(item, 'callspec', None)) is not None
        and (params := callspec.params).get('destination') in {'beside', 'moved'}
    }
    copies = {}
    for specimen, suffix in sorted(selected):
        root = tmp_path_factory.mktemp(f'{specimen}-{suffix}')
        project, data, points, datasets = inputs(root, specimen)
        archive = root / f'copy.{suffix}'
        entry = archive_entry(project, data, points, datasets, specimen, suffix)
        original = inventory(project), inventory(root / 'links')
        qt_phase(root, 'write', archive=archive.as_uri(), **entry)
        assert archive.is_file(), (
            'Keep linked must publish the requested archive before opening it'
        )
        assert (inventory(project), inventory(root / 'links')) == original, (
            'Save a copy must preserve the project and measured data'
        )
        copies[specimen, suffix] = archive
    return copies


@pytest.mark.parametrize('specimen', ['scan', 'powder'])
@pytest.mark.parametrize('suffix', ['zip', 'h5'])
@pytest.mark.parametrize('destination', ['beside', 'elsewhere', 'moved'])
def test_linked_archive_open_and_locate(tmp_path, specimen, suffix, destination, beside_archives):
    project, data, points, datasets = inputs(tmp_path, specimen)
    source_bytes = inventory(project), inventory(tmp_path / 'links')
    entry = archive_entry(project, data, points, datasets, specimen, suffix)
    if destination == 'elsewhere':
        parent = tmp_path / 'other/deeper'
        parent.mkdir(parents=True)
        archive = parent / f'copy.{suffix}'
        qt_phase(tmp_path, 'roundtrip', archive=archive.as_uri(), **entry)
        assert archive.is_file(), 'Save a copy must publish the archive at the chosen distant path'
    else:
        saved = beside_archives[specimen, suffix]
        archive = tmp_path / saved.name
        shutil.copyfile(saved, archive)
        if destination == 'moved':
            target = tmp_path / 'relocated/one/two' / archive.name
            target.parent.mkdir(parents=True)
            archive.rename(target)
            qt_phase(tmp_path, 'repair', archive=target.as_uri(), **entry)
        else:
            qt_phase(tmp_path, 'read', archive=archive.as_uri(), **entry)

    assert (inventory(project), inventory(tmp_path / 'links')) == source_bytes, (
        'Copying, reopening and repairing an archive must preserve the original project and data'
    )


@pytest.mark.parametrize('release', ['26.19', '26.20'])
@pytest.mark.parametrize('suffix', ['zip', 'h5'])
def test_release_linked_archive_open_and_locate(tmp_path, release, suffix):
    _, data, points, _ = inputs(tmp_path, 'powder')
    archive = tmp_path / 'relocated/one/two' / f'copy.{suffix}'
    archive.parent.mkdir(parents=True)
    shutil.copyfile(FIXTURES / 'linked_archive_releases' / f'{release}.{suffix}', archive)
    qt_phase(
        tmp_path, 'repair', archive=archive.as_uri(), data=data.as_uri(), points=points, scan=False
    )


def test_moved_26_20_archive_ignores_different_data_with_the_same_name(tmp_path):
    _, data, points, _ = inputs(tmp_path, 'powder')
    relocated = tmp_path / 'relocated'
    archive = relocated / 'one/two/copy.zip'
    archive.parent.mkdir(parents=True)
    shutil.copyfile(FIXTURES / 'linked_archive_releases/26.20.zip', archive)

    unrelated = [[40, 83, 1], [44, 71, 2], [48, 62, 3]]
    payload = ''.join(f'{x} {y} {su}\n' for x, y, su in unrelated)
    # Guard a basename fallback and both archive-relative readings of the 26.20 path.
    for folder in (archive.parent, relocated / 'links', relocated / 'one/links'):
        folder.mkdir(parents=True, exist_ok=True)
        (folder / data.name).write_text(payload)

    qt_phase(
        tmp_path,
        'repair',
        archive=archive.as_uri(),
        data=data.as_uri(),
        points=points,
        scan=False,
        unrelated=unrelated,
    )


def test_moved_26_20_scan_archive_ignores_a_same_inventory_decoy(tmp_path):
    project, data, points, datasets = inputs(tmp_path, 'scan')
    archive = tmp_path / 'relocated/one/two/copy.zip'
    archive.parent.mkdir(parents=True)
    shutil.copyfile(FIXTURES / 'linked_archive_releases/26.20-scan.zip', archive)

    decoys = {}
    intensities = []
    for original in data.glob('*.xy'):
        header, *rows = original.read_text().splitlines()
        shifted = []
        for row in rows:
            axis, intensity, uncertainty = row.split()
            measured = float(intensity) + 1000
            intensities.append(measured)
            shifted.append(f'{axis} {measured} {uncertainty}')
        decoys[original.name] = '\n'.join([header, *shifted]) + '\n'
    assert len(decoys) == datasets, 'The decoy folder has the original scan inventory'

    # The archive stores ../../links. Cover both archive-relative readings and a sibling fallback.
    for folder in (
        archive.parents[2] / 'links',
        archive.parents[1] / 'links',
        archive.parent / 'links',
    ):
        folder.mkdir(parents=True)
        for name, payload in decoys.items():
            (folder / name).write_text(payload)

    output = qt_phase(
        tmp_path,
        'repair',
        archive=archive.as_uri(),
        decoyMinimum=min(intensities),
        **archive_entry(project, data, points, datasets, 'scan', 'zip'),
    )
    (tmp_path / 'archive-open.log').write_text(output)
