"""The ordinary project reader preserves link declarations and defers source access."""

import importlib

import pytest

from tests.fixtures.online_links.project import (
    ENTRY,
    NAMES,
    SCAN,
    digest,
    file_list_digest,
    link_experiment,
    scan_project,
    tag_value,
    write_members,
)


def load(path):
    return importlib.import_module('edi').Project.load(path)


def test_online_identity_round_trips_at_cold_open(tmp_path, monkeypatch):
    cache = tmp_path / 'cache'
    monkeypatch.setenv('EDI_CACHE_DIR', str(cache))
    source = tmp_path / 'source'
    scan_project(source, template=None)
    (source / 'analysis/analysis.edi').write_text('_edi.schema_version 2\n')
    url = f'https://raw.githubusercontent.com/o/r/{"a" * 40}/d/a.xye'
    sha = digest(b'independently identified measured data')
    link_experiment(source, url=url, digest=sha.upper(), bytes=33955)
    saved = tmp_path / 'saved'
    load(source).save_as(saved)
    load(saved)
    assert tag_value(saved, '_data_source.url') == url, 'A saved file link retains the pinned URL'
    assert tag_value(saved, '_data_source.digest') == sha, 'SHA-256 is written in lowercase'
    assert tag_value(saved, '_data_source.bytes') == '33955', (
        'The file link retains its byte count'
    )
    assert not cache.exists(), 'Opening and saving a cold reference require no cache access'


@pytest.mark.parametrize(
    ('extra', 'diagnostic'),
    [
        ({'collection_id': ENTRY}, r'(?is)(?=.*url)(?=.*collection_id)'),
        ({'digest': 'a' * 63}, r'(?i)digest'),
        ({'member': '/entry/data/I', 'file_count': 3}, r'(?is)(?=.*member)(?=.*file_count)'),
        ({'member': '/entry/data/I'}, r'(?is)(?=.*member)(?=.*sequential_fit)'),
    ],
)
def test_incompatible_link_fields_are_refused_at_open(tmp_path, extra, diagnostic):
    project = tmp_path / 'source'
    scan_project(project, template=None)
    (project / 'analysis/analysis.edi').write_text('_edi.schema_version 2\n')
    tags = {'url': 'https://example.invalid/data.h5', 'digest': 'b' * 64, **extra}
    link_experiment(project, **tags)
    with pytest.raises((ValueError, RuntimeError), match=diagnostic):
        load(project)


@pytest.mark.parametrize('template', [NAMES[1], 'p009.xye'])
def test_linked_scan_cold_open_and_save_preserve_selected_template(
    tmp_path, monkeypatch, template
):
    cache = tmp_path / 'cache'
    monkeypatch.setenv('EDI_CACHE_DIR', str(cache))
    monkeypatch.setenv('EDI_COLLECTION', str(tmp_path / 'offline-collection'))
    source = tmp_path / 'source'
    files = scan_project(source, template=template)
    checksum = file_list_digest(files)
    link_experiment(
        source,
        collection_id=ENTRY,
        digest=checksum,
        bytes=sum(map(len, files.values())),
        file_count=3,
    )
    saved = tmp_path / 'saved'

    project = load(source)
    assert len(project.experiment.data.intensity_meas) == 0, (
        'A cold linked scan opens without reading or fabricating its template data'
    )
    project.save_as(saved)
    load(saved)
    assert tag_value(saved, '_sequential_fit.template_file') == template, (
        'Cold readback preserves the saved selection before checking fetched membership'
    )
    assert tag_value(saved, '_sequential_fit.data_dir') == SCAN, (
        'A saved linked scan retains its project-relative declaration'
    )
    assert tag_value(saved, '_data_source.collection_id') == ENTRY, 'The collection ID is retained'
    assert tag_value(saved, '_data_source.digest') == checksum, (
        'The declared list digest is retained'
    )
    assert tag_value(saved, '_data_source.file_count') == '3', 'The scan stays a multi-file link'
    assert not (saved / SCAN).exists(), (
        'Saving an unresolved link creates no copied scan directory'
    )
    assert not cache.exists(), 'Cold open and save do not populate the data cache'


def test_linked_scan_template_cannot_escape_member_directory(tmp_path):
    project = tmp_path / 'source'
    files = scan_project(project, template='../p002.xye')
    link_experiment(project, collection_id=ENTRY, digest=file_list_digest(files), file_count=3)
    with pytest.raises((ValueError, RuntimeError), match=r'template.*\.\./p002\.xye'):
        load(project)


def test_multifile_link_cannot_compete_with_a_project_folder(tmp_path):
    project = tmp_path / 'source'
    files = scan_project(project)
    write_members(project, files)
    link_experiment(project, collection_id=ENTRY, digest=file_list_digest(files), file_count=3)
    with pytest.raises(
        (ValueError, RuntimeError),
        match=r'(?is)(?=.*(?:directory|folder|scans/d20))(?=.*(?:link|keep one))',
    ):
        load(project)


def test_legacy_collection_link_can_coexist_with_a_folder_scan(tmp_path):
    project = tmp_path / 'source'
    files = scan_project(project)
    write_members(project, files)
    legacy_digest = digest(files[NAMES[0]])
    link_experiment(project, collection_id=ENTRY, digest=legacy_digest)
    saved = tmp_path / 'saved'
    load(project).save_as(saved)
    assert tag_value(saved, '_data_source.digest') == legacy_digest, 'Keep the legacy digest'
    assert tag_value(saved, '_sequential_fit.data_dir') == SCAN, 'Keep the independent folder scan'
    assert tag_value(saved, '_data_source.file_count') is None, 'Do not promote a legacy file link'
