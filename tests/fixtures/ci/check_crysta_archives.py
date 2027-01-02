# SPDX-License-Identifier: BSD-3-Clause
"""crysta's archives come whole from an immutable public release, or are refused by name."""

import hashlib
import io
import json
import sys
import tarfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/ci'))
import crysta_archives  # noqa: E402

PIN, TREE, RECIPE = 'a7' * 20, 'b3' * 20, 'c4' * 20
PLATFORMS = ('linux-64', 'osx-arm64', 'win-64', 'wasm32', 'linux-64-tsan')
HOME = f'/repositories/{crysta_archives.PUBLIC_ID}/'


def archive(platform, source=PIN):
    """A packed SDK that holds its manifest alone, and its record."""
    native = platform in PLATFORMS[:3]
    ran = {'cpp_tier': {'passed': 7, 'total': 7}, 'corpus': {'passed': 3, 'total': 3}}
    manifest = {'source_sha': source, 'source_tree': TREE, 'platform': platform}
    manifest['tested'] = ran if native else {'cpp_tier': 'linux-64', 'corpus': 'linux-64'}
    data, packed = json.dumps(manifest).encode(), io.BytesIO()
    with tarfile.open(fileobj=packed, mode='w:gz') as made:
        member = tarfile.TarInfo('share/crysta-sdk/manifest.json')
        member.size = len(data)
        made.addfile(member, io.BytesIO(data))
    record = {
        'sha': PIN,
        'tree': TREE,
        'platform': platform,
        'archive_sha256': hashlib.sha256(packed.getvalue()).hexdigest(),
        'cpp_tests': '7/7' if native else 'linux-64',
        'corpus_cases': '3/3' if native else 'linux-64',
        'recipe': 'd5' * 32,
        'run': 23,
        'attempt': 1,
        'job': f'crysta-sdk / crysta SDK · {platform}',
    }
    return packed.getvalue(), record


class Release:
    """What the stand-in GitHub holds. A test changes one thing, then `serve` lays it out."""

    def __init__(self):
        self.files, self.records = {}, {}
        for platform in PLATFORMS:
            name = f'crysta-sdk-{PIN}-{platform}.tar.gz'
            data, self.records[platform] = archive(platform)
            self.files[name] = data
            digest = hashlib.sha256(data).hexdigest()
            self.files[f'{name}.sha256'] = f'{digest}  {name}\n'.encode()
        self.build = {
            'crysta': PIN,
            'tree': TREE,
            'set': 'full',
            'source': 1280139964,
            'producer': 1505732032,
            'recipe': RECIPE,
            'run': 23,
        }
        self.qualification = {'commit': PIN, 'set': 'full'}
        self.about = {'draft': False, 'immutable': True}
        self.tag = {'type': 'commit', 'sha': RECIPE}
        self.place = {'status': 'ahead'}
        self.broken, self.left_out, self.busy, self.asked = '', '', 0, []

    def serve(self):
        files = dict(self.files)
        for platform, record in self.records.items():
            files[f'crysta-sdk-{platform}.json'] = json.dumps(record).encode()
        files['build.json'] = json.dumps(self.build).encode()
        files['qualification.json'] = json.dumps(self.qualification).encode()
        files.pop(self.left_out, None)
        assets, self.data = [], {}
        for at, (name, data) in enumerate(files.items(), 1):
            digest = f'sha256:{hashlib.sha256(data).hexdigest()}'
            assets.append({'id': at, 'name': name, 'digest': digest})
            self.data[at] = data + b'x' if name == self.broken else data
        self.answers = {
            f'releases/tags/build-{PIN}': {**self.about, 'assets': assets},
            f'git/ref/tags/build-{PIN}': {'object': self.tag},
            f'compare/{RECIPE}...main': self.place,
        }


@pytest.fixture
def release(monkeypatch):
    held = Release()

    class Answer(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            held.asked.append((self.path, self.headers.get('Authorization')))
            path = self.path.removeprefix(HOME)
            if held.busy:
                held.busy -= 1
                return self.say(503)
            if path.startswith('releases/assets/'):
                # GitHub sends a download on to another host.
                return self.say(302, to=f'/store/{path.rsplit("/", 1)[1]}')
            if path.startswith('/store/'):
                return self.say(200, held.data[int(path.rsplit('/', 1)[1])])
            if path not in held.answers:
                return self.say(404)
            return self.say(200, json.dumps(held.answers[path]).encode())

        def say(self, status, data=b'', to=None):
            self.send_response(status)
            if to:
                self.send_header('Location', to)
            self.send_header('Content-Length', str(len(data)))
            self.end_headers()
            self.wfile.write(data)

    server = ThreadingHTTPServer(('127.0.0.1', 0), Answer)
    threading.Thread(target=server.serve_forever, args=(0.02,), daemon=True).start()
    monkeypatch.setattr(crysta_archives, 'API', f'http://127.0.0.1:{server.server_port}')
    monkeypatch.setattr(crysta_archives.time, 'sleep', lambda _: None)
    for name in ('GH_TOKEN', 'GITHUB_RUN_ID', 'CRYSTA_SDK_ARCHIVES'):
        monkeypatch.delenv(name, raising=False)
    yield held
    server.shutdown()
    server.server_close()


def take(release, into, *platforms):
    release.serve()
    crysta_archives.take(PIN, into, list(platforms or ['linux-64']))


def test_every_platform_is_taken_with_its_checksum_and_record(release, tmp_path):
    take(release, tmp_path, *PLATFORMS)
    assert sorted(path.name for path in tmp_path.iterdir()) == sorted(PLATFORMS)
    for platform in PLATFORMS:
        name = f'crysta-sdk-{PIN}-{platform}.tar.gz'
        found = {path.name: path.read_bytes() for path in (tmp_path / platform).iterdir()}
        assert found.keys() == {name, f'{name}.sha256', f'crysta-sdk-{platform}.json'}
        assert found[name] == release.files[name]


def test_no_login_is_needed_and_a_token_stays_with_github(release, tmp_path, monkeypatch):
    take(release, tmp_path)
    assert {token for _, token in release.asked} == {None}
    release.asked.clear()
    monkeypatch.setenv('GH_TOKEN', 'stand-in')
    take(release, tmp_path)
    assert all((token is None) is path.startswith('/store/') for path, token in release.asked)


def test_a_busy_github_is_asked_again(release, tmp_path):
    release.busy = 2
    take(release, tmp_path)
    release.busy = 99
    with pytest.raises(crysta_archives.RefusedError, match='HTTP 503'):
        take(release, tmp_path)


def test_a_commit_without_a_release_is_refused_at_once(release, tmp_path, monkeypatch, capsys):
    release.serve()
    del release.answers[f'releases/tags/build-{PIN}']
    monkeypatch.setattr(
        sys,
        'argv',
        ['crysta_archives.py', 'take', '--sha', PIN, '--archives', str(tmp_path), 'linux-64'],
    )
    assert crysta_archives.main() == 1, 'CI must stop when the pinned release does not exist'
    error = capsys.readouterr().err
    assert PIN in error and 'has no release' in error and 'public repository' in error, (
        'The refusal names the missing commit and where it must be published'
    )
    assert [path for path, _ in release.asked] == [HOME + f'releases/tags/build-{PIN}'], (
        'A missing pinned release cannot fall back to another release'
    )
    assert not list(tmp_path.iterdir()), 'No archive is handed on when the release is missing'


ARCHIVE = f'crysta-sdk-{PIN}-linux-64.tar.gz'
CASES = {
    'draft': (lambda r: r.about.update(draft=True), 'can still be changed'),
    'mutable': (lambda r: r.about.update(immutable=False), 'can still be changed'),
    'unsaid': (lambda r: r.about.pop('immutable'), 'can still be changed'),
    'a-platform-short': (
        lambda r: setattr(r, 'left_out', 'crysta-sdk-win-64.json'),
        'other files than expected: crysta-sdk-win-64.json',
    ),
    'an-extra-file': (lambda r: r.files.update({'notes.txt': b''}), 'notes.txt'),
    'tag-object': (lambda r: r.tag.update(type='tag'), 'is not at a commit'),
    'off-main': (lambda r: r.place.update(status='diverged'), 'not on the public main'),
    'changed-archive': (lambda r: setattr(r, 'broken', ARCHIVE), 'not the file GitHub recorded'),
    'changed-build': (lambda r: setattr(r, 'broken', 'build.json'), 'not the file GitHub'),
    'other-commit': (lambda r: r.build.update(crysta='f0' * 20), 'another crysta'),
    'linux-set': (lambda r: r.build.update(set='linux'), 'another set'),
    'other-source': (lambda r: r.build.update(source=1), 'another source'),
    'other-producer': (lambda r: r.build.update(producer=1), 'another producer'),
    'other-recipe': (lambda r: r.build.update(recipe='f0' * 20), 'another recipe'),
    'unqualified': (lambda r: r.qualification.update(set='linux'), 'the qualification'),
    'other-tree': (lambda r: r.build.update(tree='f0' * 20), 'another tree'),
    'other-archive': (
        lambda r: r.records['linux-64'].update(archive_sha256='0' * 64),
        'the record does not hold',
    ),
    'untested': (
        lambda r: r.records['linux-64'].update(cpp_tests='6/7'),
        'the record does not hold',
    ),
}


@pytest.mark.parametrize(('change', 'reason'), CASES.values(), ids=CASES)
def test_a_wrong_release_is_refused_and_leaves_nothing(release, tmp_path, change, reason):
    change(release)
    with pytest.raises(crysta_archives.RefusedError, match=reason):
        take(release, tmp_path)
    assert list(tmp_path.iterdir()) == []


def test_a_wrong_checksum_is_refused_even_when_the_file_matches_github(release, tmp_path, capfd):
    checksum = f'{ARCHIVE}.sha256'
    release.files[checksum] = f'{"0" * 64}  {ARCHIVE}\n'.encode()
    with pytest.raises(crysta_archives.RefusedError, match='linux-64: the record does not hold'):
        take(release, tmp_path)
    assert 'checksum' in capfd.readouterr().err, (
        'The record reader reports the checksum mismatch after transport verification'
    )
    assert not list(tmp_path.iterdir()), 'An archive with a wrong checksum is never handed on'


def test_an_archive_for_another_commit_is_refused_with_valid_checksums(release, tmp_path, capfd):
    archive_bytes, _ = archive('linux-64', source='e6' * 20)
    digest = hashlib.sha256(archive_bytes).hexdigest()
    release.files[ARCHIVE] = archive_bytes
    release.files[f'{ARCHIVE}.sha256'] = f'{digest}  {ARCHIVE}\n'.encode()
    release.records['linux-64']['archive_sha256'] = digest
    with pytest.raises(crysta_archives.RefusedError, match='linux-64: the record does not hold'):
        take(release, tmp_path)
    assert f'not {PIN} on linux-64' in capfd.readouterr().err, (
        'The refusal comes from the embedded source commit, despite matching file digests'
    )
    assert not list(tmp_path.iterdir()), 'An archive from a different commit is never handed on'


def test_a_desk_takes_the_pinned_archive_once(release, tmp_path, monkeypatch):
    monkeypatch.setattr(crysta_archives, 'pinned', lambda: PIN)
    root = tmp_path / 'edi'
    (root / 'tools').mkdir(parents=True)
    (root / 'tools/ci').symlink_to(ROOT / 'tools/ci', target_is_directory=True)
    monkeypatch.setattr(crysta_archives, 'ROOT', root)
    release.serve()
    crysta_archives.desk('linux-64')
    kept = root / 'build/crysta-sdk-archives'
    assert (kept / ARCHIVE).read_bytes() == release.files[ARCHIVE]
    assert len(list(kept.iterdir())) == 3
    release.asked.clear()
    crysta_archives.desk('linux-64')
    assert release.asked == []


def test_a_desk_without_a_release_goes_on_to_the_other_ways(
    release, tmp_path, monkeypatch, capsys
):
    monkeypatch.setattr(crysta_archives, 'pinned', lambda: 'e6' * 20)
    monkeypatch.setattr(crysta_archives, 'ROOT', tmp_path)
    monkeypatch.setattr(sys, 'argv', ['crysta_archives.py', 'desk', 'linux-64'])
    release.serve()
    assert crysta_archives.main() == 0
    assert 'has no release' in capsys.readouterr().err
