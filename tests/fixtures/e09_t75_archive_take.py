"""Model the public release transport while exercising the archive CLI in a child."""

import hashlib
import io
import json
import os
import sys
import urllib.error
import urllib.parse
from pathlib import Path

from tests.fixtures.ci.check_crysta_archives import (
    ARCHIVE as NAME,
)
from tests.fixtures.ci.check_crysta_archives import (
    HOME,
    PIN,
    Release,
    crysta_archives,
)
from tests.fixtures.e09_t75_scratch import HOLD

PLATFORM = 'linux-64'
ASSET = 'releases/assets/'


def archive_take(path):
    release = Release()
    release.serve()
    files = path / 'release'
    files.mkdir()
    assets = release.answers[f'releases/tags/build-{PIN}']['assets']
    for asset in assets:
        (files / asset['name']).write_bytes(release.data[asset['id']])
    (path / 'transport.json').write_text(
        json.dumps({
            'answers': release.answers,
            'assets': {str(asset['id']): asset['name'] for asset in assets},
        })
    )
    env = {
        key: value
        for key, value in os.environ.items()
        if key not in {'GH_TOKEN', 'GITHUB_RUN_ID', 'CRYSTA_SDK_ARCHIVES'}
    }
    env['ARCHIVE_FIXTURE'] = str(path)
    return files, env


def take_command(destination):
    args = ['take', '--sha', PIN, '--archives', str(destination), PLATFORM]
    return [sys.executable, '-m', 'tests.fixtures.e09_t75_archive_take', *args]


def calls(path):
    return (path / 'calls').read_text().splitlines()


class Interrupted(io.BytesIO):
    def read(self, size=-1):
        if self.tell():
            raise OSError('download interrupted')
        return super().read(min(size, 5))


def transport(root):
    scenario = json.loads((root / 'transport.json').read_text())
    mode_file = root / 'mode'

    def open_url(request, *, timeout):  # noqa: ARG001 - urlopen signature
        path = urllib.parse.urlsplit(request.full_url).path.removeprefix(HOME)
        with (root / 'calls').open('a') as log:
            log.write(path + '\n')
        mode = mode_file.read_text() if mode_file.exists() else ''
        if path.startswith(ASSET):
            name = scenario['assets'][path.removeprefix(ASSET)]
            if name == NAME and os.environ.get('SCRATCH_READY'):
                exec(HOLD + '\nhold()', {'os': os, 'sys': sys, 'Path': Path})  # noqa: S102
            data = (root / 'release' / name).read_bytes()
            if name == NAME and mode in {'interrupted', 'interrupted-once'}:
                if mode == 'interrupted-once':
                    mode_file.unlink()
                return Interrupted(data)
            return io.BytesIO(data)
        found = scenario['answers'].get(path)
        if path == f'releases/tags/build-{PIN}':
            if mode == 'unreadable':
                raise urllib.error.HTTPError(request.full_url, 503, 'unavailable', {}, None)
            if mode == 'wrong-index':
                found['immutable'] = False
            if mode == 'changed-checksum':
                checksum = root / 'release' / f'{NAME}.sha256'
                for asset in found['assets']:
                    if asset['name'] == checksum.name:
                        asset['digest'] = (
                            'sha256:' + hashlib.sha256(checksum.read_bytes()).hexdigest()
                        )
        if found is None:
            raise urllib.error.HTTPError(request.full_url, 404, 'missing', {}, None)
        return io.BytesIO(json.dumps(found).encode())

    return open_url


if __name__ == '__main__':
    crysta_archives.urllib.request.urlopen = transport(Path(os.environ['ARCHIVE_FIXTURE']))
    crysta_archives.time.sleep = lambda _seconds: None
    raise SystemExit(crysta_archives.main())
