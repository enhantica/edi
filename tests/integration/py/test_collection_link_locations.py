"""One linked collection file is read from the collection's locations in order."""

import importlib
import json
from pathlib import Path

import pytest

from tests.fixtures.online_links.project import ENTRY, NAMES, digest, link_experiment, scan_project

FIRST = 'https://first.invalid/collection'
SECOND = 'https://second.invalid/collection'
NAME = NAMES[0]
# The two locations keep the same file at different paths, as their own indexes say.
FIRST_FILE = f'{FIRST}/data/{NAME}'
SECOND_FILE = f'{SECOND}/moved/{NAME}'


def index(folder, body, entry=ENTRY):
    file = {
        'path': f'{folder}/{NAME}',
        'format': 'xye',
        'sha256': digest(body),
        'bytes': len(body),
    }
    entry = {'id': entry, 'kind': 'data', 'name': 'One pattern', 'files': [file]}
    return json.dumps({'schema': 'edi-data-index/1', 'entries': [entry]}).encode()


class Locations:
    """Two locations answered from memory; an address in ``out`` cannot be reached."""

    def __init__(self, body, out=(), other_entry=()):
        self.files = {FIRST_FILE: body, SECOND_FILE: body}
        for base, folder in ((FIRST, 'data'), (SECOND, 'moved')):
            entry = 'another-entry' if base in other_entry else ENTRY
            self.files[f'{base}/index.json'] = index(folder, body, entry)
        self.out = out
        self.read = []
        self.streamed = []

    def transport(self, url, _limit):
        self.read.append(url)
        if url in self.out:
            return None, f'{url} is out', True
        return self.files[url], '', False

    def to_file(self, url, path, _limit):
        self.streamed.append(url)
        if url in self.out:
            return None, f'{url} is out', True
        return Path(path).write_bytes(self.files[url]), '', False


@pytest.fixture
def linked(tmp_path, monkeypatch):
    """A project linking one collection file, that file's bytes and its place in an empty cache."""
    monkeypatch.setenv('EDI_CACHE_DIR', str(tmp_path / 'cache'))
    source = tmp_path / 'source'
    body = scan_project(source, template=None)[NAME]
    (source / 'analysis/analysis.edi').write_text('_edi.schema_version 2\n')
    link_experiment(
        source, collection_id=ENTRY, file_name=NAME, digest=digest(body), bytes=len(body)
    )
    project = importlib.import_module('edi').Project.load(source)
    return project, body, tmp_path / 'cache/data' / digest(body) / NAME


def fill(project, locations, to_file=None):
    core = importlib.import_module('edi._edi')
    core._fill_linked_data(project, [FIRST, SECOND], locations.transport, None, to_file)


@pytest.mark.parametrize(
    ('out', 'other_entry', 'expected'),
    [
        ((), (), [f'{FIRST}/index.json', FIRST_FILE]),
        (
            (f'{FIRST}/index.json',),
            (),
            [f'{FIRST}/index.json', f'{SECOND}/index.json', SECOND_FILE],
        ),
        (
            (FIRST_FILE,),
            (),
            [f'{FIRST}/index.json', FIRST_FILE, f'{SECOND}/index.json', SECOND_FILE],
        ),
        ((), (FIRST,), [f'{FIRST}/index.json', f'{SECOND}/index.json', SECOND_FILE]),
    ],
    ids=['first', 'index-out', 'file-out', 'not-listed'],
)
def test_file_is_read_at_the_path_of_each_location(linked, out, other_entry, expected):
    project, body, cached = linked
    locations = Locations(body, out, other_entry)
    fill(project, locations)
    assert locations.read == expected, (
        'The next location is asked only when one is out or does not list the file'
    )
    assert cached.read_bytes() == body, 'The cache keeps the linked file under its own name'


@pytest.mark.parametrize(
    ('out', 'expected'),
    [
        ((), [FIRST_FILE]),
        ((f'{FIRST}/index.json',), [SECOND_FILE]),
        ((FIRST_FILE,), [FIRST_FILE, SECOND_FILE]),
    ],
    ids=['first', 'index-out', 'file-out'],
)
def test_file_is_streamed_from_the_addresses_the_indexes_give(linked, out, expected):
    project, body, cached = linked
    locations = Locations(body, out)
    fill(project, locations, locations.to_file)
    assert locations.streamed == expected, 'Each location is streamed from its own path, in order'
    assert not [url for url in locations.read if not url.endswith('/index.json')], (
        'Only the indexes are read whole when the file can be streamed'
    )
    assert cached.read_bytes() == body, 'The cache keeps the linked file under its own name'


def test_file_no_location_lists_is_refused(linked):
    project, body, cached = linked
    locations = Locations(body, other_entry=(FIRST, SECOND))
    with pytest.raises(ValueError, match=rf"{ENTRY}.*does not list its file '{NAME}'"):
        fill(project, locations)
    assert locations.read == [f'{FIRST}/index.json', f'{SECOND}/index.json'], (
        'Every location is asked for its index before the link is refused'
    )
    assert not cached.exists(), 'A refused link leaves nothing in the cache'


def test_file_with_every_location_out_is_not_available(linked):
    project, body, cached = linked
    locations = Locations(body, out=(f'{FIRST}/index.json', f'{SECOND}/index.json'))
    with pytest.raises(RuntimeError, match='not available offline'):
        fill(project, locations)
    assert not cached.exists(), 'An outage leaves nothing in the cache'
