# SPDX-License-Identifier: BSD-3-Clause
"""Stage the published crysta SDK for a fresh live Kafka demo checkout."""

import os
import platform
import shutil
import sys
from pathlib import Path
from tempfile import TemporaryDirectory
from urllib.request import urlopen

from tools.ci.crysta_sdk import MANIFEST, ROOT, RefusedError, archive_name, pinned, sha256

RELEASE = 'v26.18'
RELEASE_SHA = '529a7f3c82dffac07bfd57a11b08dc0cadff924f'
RELEASE_URL = f'https://github.com/enhantica/edi/releases/download/{RELEASE}'
HOST_PLATFORMS = {
    ('Darwin', 'arm64'): 'osx-arm64',
    ('Linux', 'x86_64'): 'linux-64',
    ('Windows', 'AMD64'): 'win-64',
}
ARCHIVE_HASHES = {
    'osx-arm64': 'b2ff5d2366e14813e9000fd0e659e3aa81763869bd78ec28d5590bb838047cd4',
    'linux-64': 'df67ff89d0aecf3c4a225a0243dce649a0646d098342156135a62bd48d6099aa',
    'win-64': '1c50f83aedd9f0825be98600ca04167e3f68c25a3869a1ff95cc36d554bdefb6',
}


def stage_sdk() -> None:
    """Download the archive once. The normal app build unpacks and checks it."""
    if any(os.environ.get(key) for key in ('CI', 'CRYSTA_SDK_DIR', 'EDI_CRYSTA_PREFIX')):
        return
    target = HOST_PLATFORMS.get((platform.system(), platform.machine()))
    sha = pinned()
    if target is None or sha != RELEASE_SHA:
        return  # The normal app build reports which SDK it requires.
    cache = ROOT / 'build' / 'crysta-sdk' / f'{sha}-{target}'
    if (cache / '.sdk-sha256').is_file() and (cache / MANIFEST).is_file():
        return
    archives = Path(os.environ.get('CRYSTA_SDK_ARCHIVES') or ROOT / 'build/crysta-sdk-archives')
    archive = archives / archive_name(sha, target)
    if archive.is_file():
        return
    archives.mkdir(parents=True, exist_ok=True)
    print(f'Downloading the crysta SDK for {target} from Edi {RELEASE}', flush=True)
    with TemporaryDirectory(dir=archives) as temporary:
        download = Path(temporary) / archive.name
        with (
            urlopen(f'{RELEASE_URL}/{archive.name}', timeout=60) as response,  # noqa: S310
            download.open('wb') as output,
        ):
            shutil.copyfileobj(response, output)
        if sha256(download) != ARCHIVE_HASHES[target]:
            raise RefusedError(f'SHA-256 check failed for {archive.name}')
        download.replace(archive)


if __name__ == '__main__':
    try:
        stage_sdk()
    except (OSError, RefusedError) as error:
        print(f'Kafka demo could not stage the crysta SDK: {error}', file=sys.stderr)
        sys.exit(1)
