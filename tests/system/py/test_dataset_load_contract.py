"""Batch organization and copy defaults use independent synthetic file inputs."""

import json
import re
import shutil
from pathlib import Path

import pytest

from tests.integration.app.online_load_host import run_online_host


@pytest.fixture(scope='module')
def dataset_host(tmp_path_factory):
    with run_online_host(
        tmp_path_factory.mktemp('dataset-loader'),
        load_groups_only=True,
        failure_entries=False,
        offline_http=True,
        session_type='DatasetLoadSession',
    ) as host:
        yield host


@pytest.fixture(scope='module')
def dataset_save_host(tmp_path_factory):
    with run_online_host(
        tmp_path_factory.mktemp('dataset-save'),
        failure_entries=False,
        offline_http=True,
        session_type='DatasetLoadSession',
    ) as host:
        yield host


def inputs(host, folder, count, total_bytes=None):
    folder.mkdir()
    files, rows = [], []
    for index in range(count):
        values = [
            [21.5 + k * 0.7, 17.25 + index * 11 + k * (2.5 + index), 0.75 + k * 0.25]
            for k in range(4)
        ]
        path = folder / f'sample{index}.xye'
        path.write_text(''.join(' '.join(map(str, row)) + '\n' for row in values))
        files.append(path.as_uri())
        rows.append(values)
    if total_bytes is not None:
        first = Path(folder / f'sample{count - 1}.xye')
        with first.open('r+b') as file:
            file.truncate(
                total_bytes
                - sum(path.stat().st_size for path in folder.glob('*.xye') if path != first)
            )
    record = {
        'files': files,
        'rows': rows,
        'bytes': sum(path.stat().st_size for path in folder.glob('*.xye')),
    }
    (host.mailbox / 'datasets.json').write_text(json.dumps(record))
    return record


@pytest.mark.parametrize('count', [4, 5, 6, 19, 20, 21])
def test_file_count_defaults_and_fit_wording(dataset_host, tmp_path, count):
    inputs(dataset_host, tmp_path / 'external-data', count)
    dataset_host.check('dataset_defaults')


@pytest.mark.parametrize('size', [50 * 1024 * 1024 - 1, 50 * 1024 * 1024, 50 * 1024 * 1024 + 1])
def test_copy_size_default_at_each_boundary(dataset_host, tmp_path, size):
    inputs(dataset_host, tmp_path / 'external-data', 2, size)
    dataset_host.check('dataset_defaults')


def test_separate_equals_individual_copies_and_switches_to_joint(dataset_host, tmp_path):
    inputs(dataset_host, tmp_path / 'external-data', 3)
    # Run the publication and the subsequent Fit independently so either failure is visible.
    failures = []
    checks = [
        ('dataset_separate', ''),
        ('single_batch_fit', 'ordinary'),
        ('single_batch_fit', 'replace-scan'),
    ]
    for case, state in checks:
        try:
            dataset_host.check(case, state)
        except AssertionError as error:
            failures.append(str(error))
    assert not failures, 'Separate loading and the first Fit both retain Single: ' + '\n'.join(
        failures
    )


def test_scan_links_external_files_and_stays_single(dataset_host, tmp_path):
    inputs(dataset_host, tmp_path / 'external-data', 3)
    dataset_host.check('dataset_scan')


def test_scan_template_choice_is_undoable(dataset_host, tmp_path):
    inputs(dataset_host, tmp_path / 'external-data', 3)
    dataset_host.check('dataset_template')


def test_missing_external_scan_opens_and_locate_restores_it(dataset_host, tmp_path):
    folder = tmp_path / 'external-data'
    record = inputs(dataset_host, folder, 3)
    moved = tmp_path / 'moved-data'
    record['moved'] = moved.as_uri()
    (dataset_host.mailbox / 'datasets.json').write_text(json.dumps(record))
    dataset_host.check('linked_prepare')
    folder.rename(moved)
    dataset_host.check('linked_reopen')


def test_included_external_scan_reopens_without_the_source_folder(dataset_host, tmp_path):
    folder = tmp_path / 'external-data'
    inputs(dataset_host, folder, 3)
    dataset_host.check('included_prepare')
    folder.rename(tmp_path / 'moved-data')
    dataset_host.check('included_reopen')


@pytest.mark.parametrize(
    ('count', 'size'), [(20, None), (21, None), (2, 50 * 1024 * 1024), (2, 50 * 1024 * 1024 + 1)]
)
def test_include_data_on_save_follows_copy_defaults(dataset_save_host, tmp_path, count, size):
    inputs(dataset_save_host, tmp_path / 'external-data', count, size)
    dataset_save_host.check('save_policy')


def uncounted(written, linked):
    """The bytes of a save that its size question leaves out, or counts otherwise.

    Nothing is calculated to count a save, so the calculated columns of the data are not in it; and the
    scan folder is counted under its linked name, not under the name of the copy.
    """
    (experiment,) = (written / 'experiments').glob('*.edi')
    head, table = experiment.read_text().split('loop_\n_data.')
    lines = ('_data.' + table).splitlines()
    tags = [line for line in lines if line.startswith('_data.')]
    rows = [line.split() for line in lines[len(tags) :] if line.strip()]
    assert len(rows) == 4 and all(len(row) == len(tags) for row in rows), (
        'The saved experiment holds the four authored points of its first file'
    )
    calculated = [
        tags.index('_data.' + name)
        for name in ('d_spacing', 'intensity_calc', 'intensity_bkg', 'calc_status')
    ]
    columns = sum(
        len(tags[column]) + 1 + sum(len(row[column]) + 1 for row in rows) for column in calculated
    )
    folders = [
        re.search(
            r'(?m)^_sequential_fit\.data_dir (.+)$', (root / 'analysis/analysis.edi').read_text()
        )
        for root in (written, linked)
    ]
    assert all(folders), 'The project names the folder of its scan before and after the save'
    return columns + len(folders[0][1]) - len(folders[1][1])


@pytest.mark.parametrize('size', [100 * 1024 * 1024 - 1, 100 * 1024 * 1024, 100 * 1024 * 1024 + 1])
def test_large_save_warning_boundary_and_choices(dataset_save_host, tmp_path, size):
    external = tmp_path / 'external-data'
    record = inputs(dataset_save_host, external, 2)
    record['warning'] = True
    (dataset_save_host.mailbox / 'datasets.json').write_text(json.dumps(record))
    dataset_save_host.check('save_policy')
    receipt = json.loads((dataset_save_host.mailbox / 'save-plan.json').read_text())
    project = Path(receipt['path'])
    linked = shutil.copytree(project, tmp_path / 'original-linked')
    dataset_save_host.check('save_warning_reference')
    reference_files = [path for path in project.rglob('*') if path.is_file()]
    assert (project / 'project.edi').is_file(), 'The real Save wrote the unpadded project'
    for source in external.iterdir():
        copies = [path for path in reference_files if path.name == source.name]
        assert len(copies) == 1 and copies[0].read_bytes() == source.read_bytes(), (
            'The reference save carries each independently authored measurement exactly once'
        )
    baseline = sum(file.stat().st_size for file in reference_files) - uncounted(project, linked)
    assert 0 < baseline < size, 'The fixture can reach the limit with one carried file'
    project.rename(tmp_path / 'included-reference')
    # Restore the original linked files at the same path for the boundary Save.
    linked.rename(project)
    with (project / 'padding.bin').open('xb') as padding:
        padding.truncate(size - baseline)
    receipt.update(target=size, files=len(reference_files) + 1)
    (dataset_save_host.mailbox / 'save-plan.json').write_text(json.dumps(receipt))
    dataset_save_host.check('save_warning')
