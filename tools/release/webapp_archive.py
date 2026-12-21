# SPDX-License-Identifier: BSD-3-Clause
"""Archive the web app the Pages workflow built from the release commit, for the release.

Run as ``python tools/release/webapp_archive.py --repo <repo> --publication publication
--artifact <id> --digest sha256:<hex>``, with the artifact the release command proved.

A rerun after the release was published takes the archive that release already carries: a Pages
artifact rebuilt at the same commit can hold other bytes, and an older one may have expired.
"""

import argparse
import hashlib
import json
import subprocess
import tempfile
import zipfile
from pathlib import Path

from promote import extract
from publish_assets import optional_api

ARTIFACT = 'pages-webapp'


def proven_artifact(repo: str, commit: str, artifact: str, digest: str) -> int:
    """The web app artifact the release command proved, checked as a main build at this commit."""
    item = json.loads(
        subprocess.check_output(['gh', 'api', f'repos/{repo}/actions/artifacts/{artifact}'])
    )
    run = item.get('workflow_run') or {}
    if (
        item.get('name') != ARTIFACT
        or item.get('expired')
        or run.get('head_sha') != commit
        or run.get('head_branch') != 'main'
    ):
        raise RuntimeError(f'Artifact {artifact} is not a {ARTIFACT} built on main at {commit}')
    if not digest.startswith('sha256:') or item.get('digest') != digest:
        raise RuntimeError(f'Artifact {artifact} is not the one proven ({digest})')
    return int(item['id'])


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


def source_name(version: str) -> str:
    """The release asset that names the Pages artifact its web app archive was made from."""
    return f'EasyDiffraction-{version}-webapp-source.json'


def source_record(artifact: int | str, digest: str, archive: Path) -> str:
    """The receipt binding the archive's bytes to the artifact the release command proved."""
    with archive.open('rb') as stream:
        made = 'sha256:' + hashlib.file_digest(stream, 'sha256').hexdigest()
    record = {'artifact': str(artifact), 'digest': digest, 'archive': archive.name, 'sha256': made}
    return json.dumps(record, indent=2, sort_keys=True) + '\n'


def recover_published(
    repo: str, release: dict, target: Path, artifact: str = '', digest: str = ''
) -> bool:
    """Take the archive this version's published release carries; False when it is not published.

    The bytes must match the digest GitHub records for that asset, and the release's source receipt
    must name the artifact and digest this run was given, else the retry stops: a release another
    publication left behind is never taken as this one's.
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
    receipt = target.parent / source_name(release['version'])
    names = {asset['name'] for asset in published.get('assets', [])}
    if receipt.name not in names:
        target.unlink()
        raise ValueError(f'{tag} carries no {receipt.name}; its web app source is unknown')
    download_asset(repo, tag, receipt.name, target.parent)
    if receipt.read_text(encoding='utf-8') != source_record(artifact, digest, target):
        target.unlink()
        receipt.unlink()
        raise ValueError(f'{tag} published a web app made from another artifact than {artifact}')
    return True


def attach(repo: str, publication: Path, artifact: str, digest: str) -> str:
    """Put the release's web app archive into the publication's assets; returns its name."""
    release = json.loads((publication / 'release.json').read_text(encoding='utf-8'))
    name = f'EasyDiffraction-{release["version"]}-webapp.zip'
    if recover_published(repo, release, publication / 'assets' / name, artifact, digest):
        return name
    number = proven_artifact(repo, release['commit'], artifact, digest)
    with tempfile.TemporaryDirectory() as scratch:
        download = Path(scratch) / 'webapp.zip'
        with download.open('wb') as stream:
            subprocess.run(
                ['gh', 'api', f'repos/{repo}/actions/artifacts/{number}/zip'],
                stdout=stream,
                check=True,
            )
        with download.open('rb') as stream:
            if 'sha256:' + hashlib.file_digest(stream, 'sha256').hexdigest() != digest:
                raise RuntimeError(f'The downloaded artifact {number} differs from the proven one')
        extract(download, Path(scratch) / 'site')
        if not (Path(scratch) / 'site/index.html').is_file():
            raise RuntimeError('The web app artifact has no start page')
        # The release it is archived as, which the page passes to the app.
        build = Path(scratch) / 'site/build.json'
        folders = json.loads(build.read_text(encoding='utf-8'))
        folders['release'] = {'version': release['version'], 'commit': release['commit']}
        build.write_text(json.dumps(folders, indent=2) + '\n', encoding='utf-8')
        write_archive(Path(scratch) / 'site', publication / 'assets' / name)
    receipt = publication / 'assets' / source_name(release['version'])
    receipt.write_text(
        source_record(number, digest, publication / 'assets' / name), encoding='utf-8'
    )
    return name


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--repo', required=True)
    parser.add_argument('--publication', required=True, type=Path)
    parser.add_argument('--artifact', required=True, help='the proven pages-webapp artifact ID')
    parser.add_argument('--digest', required=True, help='its digest, sha256:...')
    args = parser.parse_args()
    print(attach(args.repo, args.publication, args.artifact, args.digest))


if __name__ == '__main__':
    main()
