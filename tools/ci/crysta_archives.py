# SPDX-License-Identifier: BSD-3-Clause
"""Take a crysta commit's archives from its release in the public crysta repository (ADR-0148).

    python3 tools/ci/crysta_archives.py take --sha SHA --archives DIR PLATFORM...
        each platform's archive, checksum and record into DIR/<platform>
    python3 tools/ci/crysta_archives.py desk PLATFORM
        the pinned commit's archive into the folder crysta_sdk.py reads, unless it is there; when
        there is no release yet, says so and leaves the refusal to crysta_sdk.py

A release is taken whole or refused by name: it is immutable, holds every platform, its tag is a
commit of the public main, and each file taken has the digest GitHub recorded for it. Nothing is
built or waited for here. No login is needed; a token in GH_TOKEN only raises GitHub's limit.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.error
import urllib.request
from pathlib import Path

from crysta_fetch import SOURCE_ID
from crysta_sdk import MANIFEST, PLATFORMS, RefusedError, archive_name, pinned

ROOT = Path(__file__).resolve().parents[2]
# The public crysta repository, by its id: a rename changes nothing here.
PUBLIC_ID = 1505732032
API = 'https://api.github.com'
COMMIT = re.compile(r'[0-9a-f]{40}')
DIGEST = re.compile(r'sha256:[0-9a-f]{64}')
TRIES = 4


def request(path: str, accept: str) -> urllib.request.Request:
    """A request that hands the token to GitHub alone, not to the host a download moves to."""
    asked = urllib.request.Request(  # noqa: S310 - one fixed https address
        f'{API}/repositories/{PUBLIC_ID}/{path}', headers={'Accept': accept}
    )
    if token := os.environ.get('GH_TOKEN'):
        asked.add_unredirected_header('Authorization', f'Bearer {token}')
    return asked


def read(path: str, accept: str, out: Path | None = None) -> bytes | None:
    """One answer, or None when GitHub has no such thing. A file goes to `out`."""
    for left in reversed(range(TRIES)):
        try:
            with urllib.request.urlopen(request(path, accept), timeout=60) as answer:  # noqa: S310
                if out is None:
                    return answer.read()
                with out.open('wb') as file:
                    shutil.copyfileobj(answer, file, 1 << 20)
                return b''
        except urllib.error.HTTPError as error:
            if error.code == 404:
                return None
            why, again = f'HTTP {error.code}', error.code in {403, 429} or error.code >= 500
        except OSError as error:
            why, again = str(error), True
        if not again or not left:
            break
        time.sleep(5 * (TRIES - left))
    raise RefusedError(f'GitHub does not answer {path}: {why}')


def answer(path: str) -> dict | None:
    data = read(path, 'application/vnd.github+json')
    return None if data is None else json.loads(data)


def release_files(sha: str) -> tuple[dict[str, dict], str]:
    """The release's files by name, and the recipe commit its tag is at."""
    tag = f'build-{sha}'
    found = answer(f'releases/tags/{tag}')
    if found is None:
        raise RefusedError(f'crysta {sha} has no release: build it in the public repository first')
    if found.get('draft') is not False or found.get('immutable') is not True:
        raise RefusedError(f'{tag} can still be changed')
    files = {each['name']: each for each in found['assets']}
    wanted = {'build.json', 'qualification.json'}
    for platform in PLATFORMS:
        name = archive_name(sha, platform)
        wanted |= {name, f'{name}.sha256', f'crysta-sdk-{platform}.json'}
    if files.keys() != wanted:
        raise RefusedError(
            f'{tag} has other files than expected: {", ".join(sorted(files.keys() ^ wanted))}'
        )
    at = (answer(f'git/ref/tags/{tag}') or {}).get('object') or {}
    if at.get('type') != 'commit' or not COMMIT.fullmatch(str(at.get('sha'))):
        raise RefusedError(f'{tag} is not at a commit')
    recipe = at['sha']
    place = answer(f'compare/{recipe}...main') or {}
    if place.get('status') not in {'ahead', 'identical'}:
        raise RefusedError(f'{tag} is at {recipe}, which is not on the public main')
    return files, recipe


def download(file: dict, folder: Path) -> Path:
    """One file of the release, with the digest GitHub recorded for it."""
    out = folder / file['name']
    if read(f'releases/assets/{file["id"]}', 'application/octet-stream', out) is None:
        raise RefusedError(f'{file["name"]} is gone')
    digest = hashlib.sha256()
    with out.open('rb') as stream:
        while block := stream.read(1 << 20):
            digest.update(block)
    said = str(file.get('digest'))
    if not DIGEST.fullmatch(said) or said != f'sha256:{digest.hexdigest()}':
        raise RefusedError(f'{file["name"]} is not the file GitHub recorded: {said}')
    return out


def built(files: dict[str, dict], sha: str, recipe: str, folder: Path) -> dict:
    """What the release says was built: this commit, whole, qualified, by that recipe."""
    made = json.loads(download(files['build.json'], folder).read_bytes())
    passed = json.loads(download(files['qualification.json'], folder).read_bytes())
    expected = {
        'crysta': sha,
        'set': 'full',
        'source': SOURCE_ID,
        'producer': PUBLIC_ID,
        'recipe': recipe,
    }
    if wrong := [key for key, value in expected.items() if made.get(key) != value]:
        raise RefusedError(f'build.json names another {", ".join(wrong)}')
    if (passed.get('commit'), passed.get('set')) != (sha, 'full'):
        raise RefusedError('the qualification is not of this whole commit')
    return made


def take(sha: str, archives: Path, platforms: list[str]) -> None:
    """Each platform's three files, checked, or a refusal that leaves nothing behind."""
    if not COMMIT.fullmatch(sha):
        raise RefusedError(f'{sha!r} is not a full commit')
    files, recipe = release_files(sha)
    archives.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=archives, prefix='.taking-') as made_in:
        made = built(files, sha, recipe, Path(made_in))
        for platform in platforms:
            folder = Path(made_in) / platform
            folder.mkdir()
            name = archive_name(sha, platform)
            for each in (name, f'{name}.sha256', f'crysta-sdk-{platform}.json'):
                download(files[each], folder)
            record = json.loads((folder / f'crysta-sdk-{platform}.json').read_bytes())
            if record.get('tree') != made.get('tree'):
                raise RefusedError(f'{platform} was built from another tree than build.json names')
            show = [sys.executable, str(ROOT / 'tools/ci/crysta_sdk_record.py')]
            show += ['show' if os.environ.get('GITHUB_RUN_ID') else 'verify']
            show += ['--archives', str(folder), '--sha', sha, '--platform', platform]
            show += ['--recipe', str(record.get('recipe'))]
            if subprocess.run(show, check=False).returncode:
                raise RefusedError(f'{platform}: the record does not hold')
        for platform in platforms:
            shutil.rmtree(archives / platform, ignore_errors=True)
            (Path(made_in) / platform).rename(archives / platform)
    print(f'crysta-archives: {", ".join(platforms)} of crysta {sha}, built by run {made["run"]}')


def desk(platform: str) -> None:
    """The pinned archive where crysta_sdk.py looks for it."""
    sha = pinned()
    home = ROOT / 'build/crysta-sdk' / f'{sha}-{platform}'
    if os.environ.get('CRYSTA_SDK_ARCHIVES'):
        return
    archives = ROOT / 'build/crysta-sdk-archives'
    if (home / MANIFEST).is_file() or (archives / archive_name(sha, platform)).is_file():
        return
    archives.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=archives, prefix='.desk-') as made_in:
        take(sha, Path(made_in), [platform])
        for file in sorted((Path(made_in) / platform).iterdir()):
            file.replace(archives / file.name)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='command', required=True)
    taken = sub.add_parser('take')
    taken.add_argument('--sha', required=True)
    taken.add_argument('--archives', required=True, type=Path)
    taken.add_argument('platforms', nargs='+', choices=PLATFORMS)
    sub.add_parser('desk').add_argument('platform', choices=PLATFORMS)
    args = parser.parse_args()
    try:
        if args.command == 'desk':
            desk(args.platform)
        else:
            take(args.sha, args.archives, args.platforms)
    except (RefusedError, OSError, ValueError, KeyError, TypeError) as refusal:
        print(f'crysta-archives: REFUSED: {refusal}', file=sys.stderr)
        # At a desk crysta_sdk.py refuses next and names the other ways to get an archive.
        return 0 if args.command == 'desk' else 1
    return 0


if __name__ == '__main__':
    raise SystemExit(main())
