# SPDX-License-Identifier: BSD-3-Clause
"""Prepare a GitHub prerelease draft from qualified online installers."""

import argparse
import hashlib
import json
import shutil
import subprocess
import tempfile
from pathlib import Path

from plan import is_version, markdown_note, note_interfaces, release_body, release_title
from promote import (
    ROOT,
    asset_routed_files,
    component_asset,
    components_name,
    components_validator,
    digest,
    extract,
    installer_name,
    validate_cli,
    validate_wheel,
)
from publish_assets import (
    check_existing,
    claim_reservation,
    create_draft,
    find_release,
    optional_api,
    restore_tag,
)
from versions import release_titles

PLATFORMS = {'linux-x86_64', 'macos-arm64', 'windows-x86_64'}


def testing_repository(platform: str) -> str:
    """The testing repository the preview installers were built to read."""
    policy = json.loads((ROOT / 'data/distribution.json').read_text(encoding='utf-8'))
    return policy['primary_base'] + policy['repository_paths']['testing'].format(platform=platform)


def prepare(  # noqa: PLR0914 - every platform delivery checked in one pass
    commit: str,
    deliveries: list[Path],
    *,
    mac_linux_only: bool = False,
) -> tuple[dict, str, list[tuple[Path, str]]]:
    """Validate all platform deliveries against their shared release history."""
    expected = PLATFORMS - {'windows-x86_64'} if mac_linux_only else PLATFORMS
    archives = {}
    routed: list[tuple[Path, str]] = []
    optional = {
        validator: []
        for validator in (validate_cli, validate_wheel, components_validator('testing'))
    }
    history = None
    for delivery in deliveries:
        payload = (delivery / 'preview-history.json').read_bytes()
        if history is not None and payload != history:
            raise ValueError('Platform release histories differ')
        history = payload
        metadata = json.loads((delivery / 'installer.json').read_bytes())
        receipt = json.loads((delivery / 'qualification.json').read_bytes())
        platform = metadata['platform']
        version = metadata['version']
        if platform not in expected or platform in archives:
            raise ValueError('Unexpected or duplicate installer platform')
        if not is_version(version):
            raise ValueError('Expected a calendar version')
        archive = delivery / installer_name(version, platform, 'online')
        if (
            metadata['edi_commit'] != commit
            or metadata['kind'] != 'online'
            or metadata['download'] != archive.name
            or metadata['repository_url'] != testing_repository(platform)
        ):
            raise ValueError(f'Installer identity differs for {platform}')
        if (
            receipt['passed'] is not True
            or receipt['smoke']['passed'] is not True
            or receipt['smoke']['app_version'] != version
            or receipt['smoke']['release_history_sha256'] != hashlib.sha256(payload).hexdigest()
        ):
            raise ValueError(f'Installer qualification differs for {platform}')
        checksum = digest(archive)
        if metadata['download_sha256'] != checksum:
            raise ValueError(f'Installer checksum differs for {platform}')
        archives[platform] = (archive, checksum)
        for validator, assets in optional.items():
            asset = validator(delivery, version, commit, platform)
            if asset is not None:
                assets.append((asset, digest(asset)))
        routed.extend(routed_archives(delivery, version, platform))
    if set(archives) != expected:
        raise ValueError('A qualified platform is missing')
    recorded = json.loads(history)
    (release,) = recorded['releases']
    if (
        recorded['schema'] != 'edi.preview-releases/1'
        or recorded['sequence'] != 'calendar'
        or release['commit'] != commit
        or any(
            path.name != installer_name(release['version'], platform, 'online')
            for platform, (path, _) in archives.items()
        )
    ):
        raise ValueError('Release history differs from the qualified installers')
    if any(assets and len(assets) != len(expected) for assets in optional.values()):
        raise ValueError('The prerelease must carry each asset family for all platforms together')
    attached = [
        *archives.values(),
        *(asset for assets in optional.values() for asset in assets),
        *routed,
    ]
    return release, _preview_notes(release), [*attached, manifest(deliveries[0].parent, attached)]


def routed_archives(delivery: Path, version: str, platform: str) -> list[tuple[Path, str]]:
    """The testing repository's archives the site redirects to this prerelease (voice input's).

    Each is attached on its own under the name the redirect asks for (component_asset), as a
    stable release attaches its archives (edi ADR-0071); the site keeps only the small files.
    """
    archive = delivery / components_name(version, platform, 'testing')
    if not archive.is_file():
        return []
    found = []
    with tempfile.TemporaryDirectory() as scratch:
        repository = Path(scratch) / 'repository'
        extract(archive, repository)
        for relative in sorted(asset_routed_files(repository)):
            component, file_name = relative.split('/', 1)
            if not file_name.startswith(version):
                raise ValueError(f'{relative} is not an archive of the testing release {version}')
            target = delivery / component_asset(
                platform, component, version, file_name[len(version) :]
            )
            shutil.copy2(repository / relative, target)
            found.append((target, digest(target)))
    return found


def manifest(folder: Path, attached: list[tuple[Path, str]]) -> tuple[Path, str]:
    """Write every attached file's sha256 into SHA256SUMS, itself attached beside them."""
    path = folder / 'SHA256SUMS'
    path.write_text(
        ''.join(f'{checksum}  {item.name}\n' for item, checksum in sorted(attached)),
        encoding='utf-8',
    )
    return path, digest(path)


def _preview_notes(release: dict) -> str:
    notes = []
    for group, entries in release['notes'].items():
        if entries:
            if notes:
                notes.append('')
            notes.extend([f'## {group}', ''])
            for recorded_entry in entries:
                entry = recorded_entry
                # Early CLI previews embedded the display label instead of the identifier.
                if entry.get('interfaces') == ['cli']:
                    entry = {**entry, 'interfaces': ['cli-standalone']}
                if not note_interfaces(entry):
                    raise ValueError('Every preview release note needs an interface')
                notes.append(markdown_note(entry))
    return '\n'.join(notes) + '\n'


def publish(repo: str, release: dict, notes: str, archives: list[tuple[Path, str]]) -> None:
    """Create the draft and attach only assets missing from a matching release."""
    notes = release_body(notes, release['date'])
    version = release['version']
    tag = 'v' + version
    title = release_title(version, release['date'], preview=True)
    titles = release_titles(version, release['date'], preview=True)
    command = ['gh', 'release']

    existing = find_release(repo, tag, titles)
    if existing is not None:
        existing = restore_tag(repo, existing, tag, release['commit'])
    if existing is None:
        if optional_api(repo, f'git/ref/tags/{tag}') is not None:
            raise ValueError('Release tag already exists')
        existing = create_draft(
            repo,
            {
                'tag_name': tag,
                'target_commitish': release['commit'],
                'name': title,
                'body': notes,
                'prerelease': True,
                'make_latest': 'false',
            },
        )
    existing = claim_reservation(repo, existing, release['commit'], notes)
    assets = {path.name: digest for path, digest in archives}

    def verified_assets(metadata, *, replace_draft_assets=False):
        if metadata is None or not metadata['prerelease'] or metadata['name'] not in titles:
            raise ValueError('Expected the matching testing prerelease')
        return check_existing(
            metadata, release, notes, assets, replace_draft_assets=replace_draft_assets
        )

    found = verified_assets(existing, replace_draft_assets=True)
    existing_names = {asset['name'] for asset in existing['assets']}
    for path, _ in archives:
        if path.name not in found:
            upload = [*command, 'upload', tag, str(path), '--repo', repo]
            if path.name in existing_names:
                upload.append('--clobber')
            subprocess.run(upload, check=True)
    verified = optional_api(repo, f'releases/{existing["id"]}')
    if verified_assets(verified) != set(assets):
        raise RuntimeError('Uploaded release assets could not be verified')
    print(verified['html_url'])


def main() -> None:
    """Validate the qualified delivery before touching GitHub."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', required=True)
    parser.add_argument('--commit', required=True)
    parser.add_argument('--mac-linux-only', action='store_true')
    parser.add_argument('deliveries', nargs='+', type=Path)
    args = parser.parse_args()
    publish(
        args.repo,
        *prepare(args.commit, args.deliveries, mac_linux_only=args.mac_linux_only),
    )


if __name__ == '__main__':
    main()
