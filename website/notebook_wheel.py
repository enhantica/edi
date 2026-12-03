# SPDX-License-Identifier: BSD-3-Clause
"""Run the lesson notebooks against a qualified release wheel in a separate kernel."""

from __future__ import annotations

import argparse
import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path

from render_package_index import REPOSITORY, WHEEL, gh_download, listed_wheels, sha256, versions

ROOT = Path(__file__).resolve().parents[1]
# Both qualification and public Pages run on the Linux x86-64 platform used by Colab.
TAG = 'linux_x86_64'
KERNEL_DEPENDENCIES = ('ipykernel', 'jupytext', 'nbclient', 'nbformat', 'pyyaml')
SOURCE_SETTINGS = {
    'PYTHONPATH',
    'PYTHONHOME',
    'EDI_EXTENSION_DIR',
    'EDI_SOURCE_BUILD',
    'LD_LIBRARY_PATH',
    'DYLD_LIBRARY_PATH',
    'DYLD_FALLBACK_LIBRARY_PATH',
}


def checkout() -> str:
    """The commit whose lesson records the runner reads."""
    return subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()


def wheel_name(version: str) -> str:
    """The qualified Linux wheel filename for an exact release."""
    return f'easydiffraction-{version}-cp312-abi3-{TAG}.whl'


def staged(folder: Path) -> tuple[dict, Path]:
    """Select the wheel promoted from this checkout's exact qualification run."""
    release = json.loads((folder / 'release.json').read_text(encoding='utf-8'))
    if release['commit'] != checkout() or not versions.is_version(release['version']):
        raise ValueError(
            'The staged wheel does not name this candidate commit and release version'
        )
    sums = (folder / 'assets/SHA256SUMS').read_text(encoding='utf-8').splitlines()
    releases = {
        name: digest
        for line in sums
        for digest, name in [line.split(maxsplit=1)]
        if (match := WHEEL.fullmatch(name)) and match['version'] == release['version']
    }
    asset = folder / 'assets' / wheel_name(release['version'])
    return {**release, 'mode': 'candidate-wheel', 'wheels': releases}, asset


def published(listing: Path, folder: Path) -> tuple[dict, Path]:
    """Read the latest stable publication and verify its version and tag commit."""
    pages = json.loads(listing.read_text(encoding='utf-8'))
    stable = [
        item
        for page in pages
        for item in page
        if not item['draft']
        and not item['prerelease']
        and versions.is_version(item['tag_name'][1:])
    ]
    if not stable:
        raise ValueError('No published stable release is available for the lesson notebooks')
    release = max(stable, key=lambda item: versions.version_key(item['tag_name'][1:]))
    tag = release['tag_name']
    expected = os.environ.get('EDI_DOCS_TAG')
    if expected and tag != expected:
        raise ValueError(f'The current stable release is {tag}, expected {expected}')
    version = tag[1:]
    gh_download(tag, 'release.json', folder)
    recorded = json.loads((folder / 'release.json').read_text(encoding='utf-8'))
    commit = json.loads(
        subprocess.check_output(['gh', 'api', f'repos/{REPOSITORY}/commits/{tag}'])
    )['sha']
    if (version, commit) != (recorded['version'], recorded['commit']):
        raise ValueError(f'The public release asset does not describe tag {tag} at {commit}')
    if expected and commit != checkout():
        raise ValueError(f'The notebook checkout does not match release tag {tag}')
    wheels = {name: digest for name, (_, digest) in listed_wheels([[release]]).items()}
    name = wheel_name(version)
    if name not in wheels:
        raise ValueError(f'The current stable release {tag} has no qualified Linux wheel')
    gh_download(tag, name, folder)
    return {**recorded, 'mode': 'released-wheel', 'wheels': wheels}, folder / name


def install_and_run(receipt: dict, wheel: Path, work: Path) -> None:
    """Verify the archive and run Jupyter with the installed package."""
    if not wheel.is_file() or sha256(wheel) != receipt['wheels'].get(wheel.name):
        raise ValueError(f'The release has no verified wheel {wheel.name}')
    recorded = {
        'mode': receipt['mode'],
        'version': receipt['version'],
        'commit': receipt['commit'],
        'wheels': receipt['wheels'],
        'wheel': wheel.name,
        'lesson_commit': checkout(),
    }
    proof = work / 'wheel.json'
    proof.write_text(json.dumps(recorded), encoding='utf-8')
    env = {key: value for key, value in os.environ.items() if key not in SOURCE_SETTINGS}
    kernel = work / 'kernel'
    subprocess.run([sys.executable, '-m', 'venv', kernel], env=env, check=True, cwd=work)
    python = kernel / 'bin/python'
    subprocess.run(
        [
            python,
            '-m',
            'pip',
            'install',
            '--only-binary=:all:',
            *KERNEL_DEPENDENCIES,
            wheel.resolve(),
        ],
        env=env,
        check=True,
        cwd=work,
    )
    subprocess.run(
        [python, ROOT / 'website/run_notebooks.py', '--lessons', '--wheel-receipt', proof],
        env=env,
        check=True,
        cwd=work,
    )


def main() -> None:
    """Select a staged candidate or public wheel and qualify the lesson notebooks."""
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument('--staged', type=Path)
    source.add_argument('--published', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='edi-notebook-wheel-') as scratch:
        work = Path(scratch)
        receipt, wheel = staged(args.staged) if args.staged else published(args.published, work)
        install_and_run(receipt, wheel, work)


if __name__ == '__main__':
    main()
