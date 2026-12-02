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
from promote import (
    INSTALLER_PLATFORMS,
    RECORD,
    RECORD_SCHEMA,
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


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--repo', required=True)
    parser.add_argument('--components', required=True, type=Path)
    parser.add_argument('--deliveries', required=True, type=Path)
    parser.add_argument('--output', required=True, type=Path)
    args = parser.parse_args()
    print(json.dumps({'version': stage(args.repo, args.components, args.deliveries, args.output)}))


if __name__ == '__main__':
    main()
