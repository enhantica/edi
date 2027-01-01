"""Tutorial replies keep their originating request across owner and source changes."""

import copy
import json
import os
import shutil
import sys
from contextlib import contextmanager
from pathlib import Path

import pytest

from tests.integration.app.online_load_host import run_online_host

ROOT = Path(__file__).resolve().parents[3]


@contextmanager
def open_continuation_host(base):
    collection = base / 'collection'
    shutil.copytree(ROOT / 'tests/fixtures/online_sources/easydiffraction', collection)
    index = collection / 'index.json'
    document = json.loads(index.read_text())
    for kind, entry_id in [('structure', 'tutorial-lbco'), ('data', 'tutorial-hrpt')]:
        entry = copy.deepcopy(next(row for row in document['entries'] if row['kind'] == kind))
        entry['id'] = entry_id
        document['entries'].append(entry)
    index.write_text(json.dumps(document))
    with run_online_host(
        base / 'mailbox',
        load_groups_only=False,
        failure_entries=False,
        offline_http=False,
        collection_root=collection,
        session_type='RequestContinuationSession',
        output_log=os.environ.get('EDI_CONTINUATION_HOST_LOG', str(base / 'host.log')),
    ) as host:
        yield host


@pytest.fixture(scope='module')
def continuation_host(tmp_path_factory):
    with open_continuation_host(tmp_path_factory.mktemp('request-continuations')) as host:
        yield host


@pytest.mark.parametrize(
    'accident',
    [
        'repeat',
        'back',
        'stop-new',
        'new-tutorial',
        'project-replace',
        'source-change',
        'save-files',
    ],
)
@pytest.mark.parametrize(
    'order', ['old-success', 'old-failure', 'new-before-old-success', 'new-before-old-failure']
)
def test_tutorial_reply_completes_only_its_originating_request(continuation_host, accident, order):
    continuation_host.check('tutorial_request_ownership', accident + '-' + order)


def test_staging_and_save_files_terminal_replies_keep_their_actual_request_ids(continuation_host):
    continuation_host.check('tutorial_producer_tags_each_terminal_reply')


def test_tutorial_step_goes_on_by_itself_after_a_source_change(continuation_host):
    continuation_host.check('tutorial_goes_on_after_a_source_change')


def test_tutorial_files_are_saved_where_chosen_after_a_source_change(continuation_host):
    source = ROOT / 'tests/fixtures/online_sources/easydiffraction'
    structure = (source / 'structures/lbco.cif').read_bytes()
    pattern = (source / 'data/lbco_hrpt.xye').read_bytes()
    edited = bytearray(pattern)
    edited[-1] ^= 1
    root = continuation_host.mailbox
    conflict = root / 'tutorial-conflict'
    identical = root / 'tutorial-identical'
    retry = root / 'tutorial-retry'
    linked = root / 'tutorial-link'
    directory = root / 'tutorial-directory'
    reference = root / 'tutorial-reference'
    for folder in (conflict, identical, retry, linked, directory, reference):
        folder.mkdir()
    (reference / 'lbco.cif').write_bytes(structure)
    (reference / 'hrpt.xye').write_bytes(pattern)
    (conflict / 'hrpt.xye').write_bytes(edited)
    original = identical / 'hrpt.xye'
    original.write_bytes(pattern)
    os.utime(original, (946684800, 946684800))
    modified = original.stat().st_mtime_ns
    (linked / 'hrpt.xye').symlink_to(original)
    (directory / 'hrpt.xye').mkdir()
    (directory / 'hrpt.xye' / 'user.txt').write_bytes(b'keep this file')

    continuation_host.check('tutorial_saves_where_chosen_after_a_source_change')

    assert sorted(path.name for path in conflict.iterdir()) == ['hrpt.xye'], (
        'An edited second file prevents the first file and all other output from being written'
    )
    assert (conflict / 'hrpt.xye').read_bytes() == edited, (
        'An edited file of the same length keeps every original byte'
    )
    assert sorted(path.name for path in linked.iterdir()) == ['hrpt.xye'], (
        'A link at the second name prevents any other output'
    )
    assert (linked / 'hrpt.xye').is_symlink() and (linked / 'hrpt.xye').resolve() == original, (
        'An existing link with the expected bytes stays a link to its original target'
    )
    assert (
        sorted(path.name for path in directory.iterdir()) == ['hrpt.xye']
        and (directory / 'hrpt.xye' / 'user.txt').read_bytes() == b'keep this file'
    ), 'An existing directory stays in place with its contents'
    assert original.stat().st_mtime_ns == modified, (
        'An identical file is accepted without replacing or rewriting it'
    )
    for folder in (identical, retry):
        assert {file.name: file.read_bytes() for file in folder.iterdir()} == {
            'lbco.cif': structure,
            'hrpt.xye': pattern,
        }, 'Both successful folder choices contain exactly the authored tutorial inputs'


@pytest.mark.skipif(
    sys.platform not in {'linux', 'darwin'}, reason='uses POSIX write interposition'
)
@pytest.mark.parametrize('rival', [False, True], ids=['partial', 'rival'])
def test_partial_tutorial_write_refuses_then_can_retry(tmp_path, monkeypatch, rival):
    folder = tmp_path / 'mailbox/tutorial-partial'
    folder.mkdir(parents=True)
    retry = folder.parent / 'tutorial-retry-after-fault'
    retry.mkdir()
    armed = folder.parent / 'write-receipt'
    armed.touch()
    monkeypatch.setenv('EDI_REPORT_FAULT_DIR', str(folder))
    monkeypatch.setenv(
        'EDI_REPORT_FAULT_KIND', 'tutorial-files-rival' if rival else 'tutorial-files'
    )
    monkeypatch.setenv('EDI_REPORT_FAULT_LOG', str(armed))
    with open_continuation_host(tmp_path) as host:
        host.check('tutorial_files_retry_after_write_failure', 'rival' if rival else 'partial')
    source = ROOT / 'tests/fixtures/online_sources/easydiffraction'
    structure = (source / 'structures/lbco.cif').read_bytes()
    if rival:
        assert (folder / 'lbco.cif').read_bytes() == b"another program's bytes\n", (
            'The write refusal and retry preserve the rival file that took the public name'
        )
        partial = (folder / 'moved.cif').read_bytes()
        assert 0 < len(partial) < len(structure) and structure.startswith(partial), (
            'The competing writer moved real, incomplete tutorial bytes aside'
        )
    else:
        unfinished = folder / 'lbco.cif'
        if unfinished.exists():
            partial = unfinished.read_bytes()
            assert 0 < len(partial) < len(structure) and structure.startswith(partial), (
                'Any retained file contains the actual incomplete write described by the notice'
            )
    assert {file.name: file.read_bytes() for file in retry.iterdir()} == {
        'lbco.cif': structure,
        'hrpt.xye': (source / 'data/lbco_hrpt.xye').read_bytes(),
    }, 'Retrying in another folder publishes exactly the two whole tutorial inputs'
