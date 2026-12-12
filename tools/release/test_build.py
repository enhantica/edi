# SPDX-License-Identifier: BSD-3-Clause
r"""Stage a test build's component repositories as the assets of its pre-release (edi ADR-0071).

    python tools/release/test_build.py --repo enhantica/edi --components components \\
        --deliveries preview-delivery --output test-build

`components` holds the run's qualified ``testing/<platform>/`` repositories, `deliveries` each
platform's installer artifact (its installer.json and preview-history.json). The output holds
``release/``: each archive this build changed, ``repoindex-testing-<platform>.tar.gz`` (what the
download host serves itself, with the redirects to the archives), components.json,
release-history.json for the testing feed, and SHA256SUMS. An unchanged component keeps the
files of the newer of the latest release and the latest test build (edi ADR-0111).
"""

import argparse
import json
import shutil
import tempfile
from pathlib import Path

from distribution import attach_components, manifest, reproducible_archive
from note_sections import SECTION_HEADINGS, canonical_headings
from promote import (
    INSTALLER_PLATFORMS,
    RECORD,
    RECORD_SCHEMA,
    digest,
    listed_releases,
    previous_testing_record,
    publish_components,
    release_asset_from,
    repository_path,
)
from versions import TEST_BUILDS, is_version


def test_build_versions() -> frozenset[str]:
    """Every version a published test build holds, whose archives are its assets."""
    return frozenset(
        item['tag_name'].removeprefix('v')
        for item in listed_releases(TEST_BUILDS)
        if not item.get('draft') and is_version(item['tag_name'].removeprefix('v'))
    )


def stage(repo: str, components: Path, deliveries: Path, output: Path) -> str:
    """Write the pre-release assets of the test build in `components`; return its version."""
    require_platforms(components)
    metadata = {}
    for platform in INSTALLER_PLATFORMS:
        found = [
            json.loads(path.read_text(encoding='utf-8'))
            for path in deliveries.glob('*/installer.json')
            if json.loads(path.read_text(encoding='utf-8')).get('platform') == platform
        ]
        if len(found) != 1:
            raise ValueError(f'Expected one {platform} installer, found {len(found)}')
        metadata[platform] = found[0]
    histories = {path.read_bytes() for path in deliveries.glob('*/preview-history.json')}
    if len(histories) != 1:
        raise ValueError('The platforms do not share one release history')
    history = next(iter(histories))
    version = json.loads(history)['releases'][0]['version']
    if {m['version'] for m in metadata.values()} != {version}:
        raise ValueError('The installers are not of the version their history names')
    fetch = release_asset_from((repo, TEST_BUILDS))
    previous, index_channel = previous_testing_record(repo, version, fetch)
    tests = test_build_versions() | {version}
    attached = output / 'release'
    attached.mkdir(parents=True)
    record: dict = {'schema': RECORD_SCHEMA, 'version': version, 'platforms': {}}
    with tempfile.TemporaryDirectory() as scratch:
        for platform in INSTALLER_PLATFORMS:
            where = repository_path('testing', platform)
            tree = Path(scratch) / 'tree' / where
            shutil.copytree(components / 'testing' / platform, tree)
            record['platforms'][platform] = publish_components(
                tree,
                platform,
                version,
                metadata[platform],
                previous,
                fetch,
                channel='testing',
                index_channel=index_channel,
            )
            index = Path(scratch) / 'index' / platform
            attach_components(tree, where, platform, version, attached, index, tests)
            name = f'repoindex-testing-{platform}.tar.gz'
            reproducible_archive(index, where, attached / name)
    (attached / RECORD).write_text(json.dumps(record, indent=2, sort_keys=True) + '\n')
    (attached / 'release-history.json').write_bytes(history)
    (attached / 'SHA256SUMS').write_text(manifest(attached), encoding='utf-8')
    return version


def require_platforms(components: Path) -> None:
    """Require the same component handoff from fresh and recovered qualification."""
    root = components / 'testing'
    if not root.is_dir() or {item.name for item in root.iterdir()} != set(INSTALLER_PLATFORMS):
        raise ValueError('Publish requires all platforms from one complete successful attempt')
    if any(not (root / platform / 'Updates.xml').is_file() for platform in INSTALLER_PLATFORMS):
        raise ValueError('Platform repository metadata is missing')


def publication_notes(commit: str) -> str:
    """Name the source of the qualified installer payloads in the public release."""
    return (
        f'## {SECTION_HEADINGS["Added"]}\n\n'
        f'- Test build of edi {commit}, offered to installations that include test builds.'
    )


def published(version: str, commit: str, folder: Path) -> bool:
    """Whether the tag already holds these exact qualified assets as a pre-release."""
    matches = [item for item in listed_releases(TEST_BUILDS) if item['tag_name'] == f'v{version}']
    if not matches:
        return False
    if len(matches) != 1:
        raise ValueError('The test build tag has ambiguous release records')
    (existing,) = matches
    notes = publication_notes(commit)
    legacy = notes.split('\n\n', 1)[1].removeprefix('- ')
    if (
        existing['draft']
        or not existing['prerelease']
        or existing['name'] != f'Test build {version}'
        or canonical_headings(existing['body'] or '') not in {notes, legacy}
    ):
        raise ValueError('The test build tag does not name this published pre-release')
    assets = existing['assets']
    if {item['name'] for item in assets} != {path.name for path in folder.iterdir()}:
        raise ValueError('Published test build assets differ from the qualified files')
    if len(assets) != len({item['name'] for item in assets}) or any(
        item['state'] != 'uploaded'
        or item.get('digest') != f'sha256:{digest(folder / item["name"])}'
        for item in assets
    ):
        raise ValueError('Published test build asset digests differ from the qualified files')
    return True


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--repo')
    parser.add_argument('--components', type=Path)
    parser.add_argument('--deliveries', type=Path)
    parser.add_argument('--output', type=Path)
    parser.add_argument(
        '--check-published', type=Path, help='check the staged release asset folder'
    )
    parser.add_argument('--version')
    parser.add_argument('--commit')
    args = parser.parse_args()
    if args.check_published is not None:
        if not (args.version and args.commit):
            parser.error('--check-published requires --version and --commit')
        print(
            json.dumps({
                'published': published(args.version, args.commit, args.check_published),
                'notes': publication_notes(args.commit),
            })
        )
        return
    if not (args.repo and args.components and args.deliveries and args.output):
        parser.error('--repo, --components, --deliveries and --output stage a test build')
    print(json.dumps({'version': stage(args.repo, args.components, args.deliveries, args.output)}))


if __name__ == '__main__':
    main()
