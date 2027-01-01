"""Fetch the released Linux app that interface.json names, checked against its digests there."""

import hashlib
import json
import subprocess
import sys
from pathlib import Path

CONTRACT = json.loads(Path(__file__).with_name('interface.json').read_text())


def fetch(folder):
    """Download the app's components and unpack them into folder/app."""
    folder = Path(folder).resolve()
    release = CONTRACT['release']
    folder.mkdir(parents=True)
    names = {
        part: f'component-linux-x86_64-org.easydiffraction.app-{release}{part}.7z'
        for part in CONTRACT['archives']
    }
    patterns = [word for name in names.values() for word in ('--pattern', name)]
    subprocess.run(
        ['gh', 'release', 'download', 'v' + release, '--repo', 'enhantica/edi', *patterns],
        cwd=folder,
        check=True,
    )
    for part, name in names.items():
        archive = folder / name
        if hashlib.sha256(archive.read_bytes()).hexdigest() != CONTRACT['archives'][part]:
            raise ValueError(f'{name} is not the archive that interface.json names')
        subprocess.run(
            ['7z', 'x', '-y', f'-o{folder / "app"}', str(archive)],
            check=True,
            stdout=subprocess.DEVNULL,
        )
        archive.unlink()


if __name__ == '__main__':
    fetch(sys.argv[1])
