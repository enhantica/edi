# SPDX-License-Identifier: BSD-3-Clause
"""Archive the web app the Pages workflow built from the release commit, for the release.

Run as ``python tools/release/webapp_archive.py --repo <repo> --publication publication``.

A rerun after the release was published takes the archive that release already carries: a Pages
artifact rebuilt at the same commit can hold other bytes, and an older one may have expired.
"""

import argparse
import hashlib
import json
import operator
import subprocess
import tempfile
import zipfile
from pathlib import Path

from promote import extract
from publish_assets import optional_api

ARTIFACT = 'pages-webapp'


def find_artifact(repo: str, commit: str) -> int:
    """The newest retained web app artifact built on main at this commit."""
    pages = json.loads(
        subprocess.check_output([
            'gh',
            'api',
            '--paginate',
            '--slurp',
            f'repos/{repo}/actions/artifacts?name={ARTIFACT}&per_page=100',
        ])
    )
    matches = [
        item
        for page in pages
        for item in page['artifacts']
        if not item['expired']
        and item['workflow_run']['head_sha'] == commit
        and item['workflow_run']['head_branch'] == 'main'
    ]
    if not matches:
        raise RuntimeError(f'No web app was built on main at {commit}; let Pages build it first')
    return max(matches, key=operator.itemgetter('created_at'))['id']


def write_archive(site: Path, archive: Path) -> None:
    """The site as a zip with fixed times, so a retried publication writes the same bytes."""
    files = sorted(path for path in site.rglob('*') if path.is_file())
    with zipfile.ZipFile(archive, 'x', compression=zipfile.ZIP_DEFLATED) as target:
        for path in files:
            member = zipfile.ZipInfo(
                'webapp/' + path.relative_to(site).as_posix(), (1980, 1, 1, 0, 0, 0)
            )
            member.compress_type = zipfile.ZIP_DEFLATED
            member.external_attr = 0o644 << 16
            target.writestr(member, path.read_bytes())


def download_asset(repo: str, tag: str, name: str, folder: Path) -> None:
    """One asset of a published release, downloaded into a folder."""
    subprocess.run(
        ['gh', 'release', 'download', tag, '--repo', repo, '--pattern', name],
        cwd=folder,
        check=True,
    )


def recover_published(repo: str, release: dict, target: Path) -> bool:
    """Take the archive this version's published release carries; False when it is not published.

    The bytes must match the digest GitHub records for that asset, else the retry stops.
    """
    tag = 'v' + release['version']
    published = optional_api(repo, f'releases/tags/{tag}')  # published releases only
    if published is None or published.get('draft'):
        return False
    if published.get('target_commitish') != release['commit']:
        raise ValueError(f'{tag} is published from another source')
    assets = [asset for asset in published.get('assets', []) if asset['name'] == target.name]
    if len(assets) != 1 or not str(assets[0].get('digest', '')).startswith('sha256:'):
        raise ValueError(f'{tag} is published without a verifiable {target.name}')
    download_asset(repo, tag, target.name, target.parent)
    if not target.is_file():
        raise ValueError(f'{tag} has no asset {target.name}')
    with target.open('rb') as stream:
        actual = hashlib.file_digest(stream, 'sha256').hexdigest()
    if 'sha256:' + actual != assets[0]['digest']:
        target.unlink()
        raise ValueError(f'The downloaded {target.name} differs from the one {tag} published')
    return True


def attach(repo: str, publication: Path) -> str:
    """Put the release's web app archive into the publication's assets; returns its name."""
    release = json.loads((publication / 'release.json').read_text(encoding='utf-8'))
    name = f'EasyDiffraction-{release["version"]}-webapp.zip'
    if recover_published(repo, release, publication / 'assets' / name):
        return name
    artifact = find_artifact(repo, release['commit'])
    with tempfile.TemporaryDirectory() as scratch:
        download = Path(scratch) / 'webapp.zip'
        with download.open('wb') as stream:
            subprocess.run(
                ['gh', 'api', f'repos/{repo}/actions/artifacts/{artifact}/zip'],
                stdout=stream,
                check=True,
            )
        extract(download, Path(scratch) / 'site')
        if not (Path(scratch) / 'site/index.html').is_file():
            raise RuntimeError('The web app artifact has no start page')
        # The release it is archived as, which the page passes to the app.
        build = Path(scratch) / 'site/build.json'
        folders = json.loads(build.read_text(encoding='utf-8'))
        folders['release'] = {'version': release['version'], 'commit': release['commit']}
        build.write_text(json.dumps(folders, indent=2) + '\n', encoding='utf-8')
        write_archive(Path(scratch) / 'site', publication / 'assets' / name)
    return name


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--repo', required=True)
    parser.add_argument('--publication', required=True, type=Path)
    args = parser.parse_args()
    print(attach(args.repo, args.publication))


if __name__ == '__main__':
    main()
