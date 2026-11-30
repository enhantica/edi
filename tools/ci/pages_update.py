#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-3-Clause
"""Publish one site component while preserving the last deployed counterpart."""

import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import xml.etree.ElementTree as ET  # noqa: S405 - qualified Pages artifacts
from operator import itemgetter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / 'tools/release'))
from assistants import DISTRIBUTION_SETTINGS, component_distributed  # noqa: E402
from legacy_feed import has_new, legacy, publishable, serialize  # noqa: E402
from promote import asset_routed_files  # noqa: E402
from versions import PATTERN, version_key  # noqa: E402

# The crysta commits a site's content was checked against (edi ADR-0083). What a publisher keeps
# is checked against them again, so no component owns the record and none may drop it.
CHECKED = 'crysta-commits.json'


def _ever_deployed(repo: str) -> bool:
    """Whether any github-pages deployment of the repository ever succeeded."""

    def api(path):
        return json.loads(subprocess.check_output(['gh', 'api', path], text=True))

    deployments = api(f'repos/{repo}/deployments?environment=github-pages&per_page=100')
    return any(
        status.get('state') == 'success'
        for deployment in deployments
        for status in api(f'repos/{repo}/deployments/{deployment["id"]}/statuses?per_page=100')
    )


def deployed_base(artifacts, read_jobs) -> dict:
    """Find the newest artifact with a successful matching deployment step."""
    for artifact in sorted(artifacts, key=itemgetter('created_at'), reverse=True):
        if artifact.get('expired'):
            continue
        name = artifact['name']
        match = re.fullmatch(r'pages-site-(docs|wasm|installers|release)-(\d+)', name)
        if name != 'github-pages' and not match:
            continue
        component = match[1] if match else None
        attempt = int(match[2]) if match else None
        labels = {
            'docs': 'documentation',
            'wasm': 'WebAssembly',
            'installers': 'installers',
            'release': 'release',
        }
        step_name = (
            f'Deploy {labels[component]} to GitHub Pages'
            if component
            else 'Deploy to GitHub Pages'
        )
        jobs = read_jobs(artifact['workflow_run']['id'], attempt)
        for job in jobs:
            if any(
                step.get('name') == step_name
                and step.get('conclusion') == 'success'
                and step.get('completed_at', '') >= artifact['created_at']
                for step in job.get('steps', [])
            ):
                return artifact
    raise RuntimeError(
        'No retained deployed site artifact; build and publish a complete site first'
    )


def overlay_component(site: Path, incoming: Path, component: str, *, first: bool = False) -> None:
    """Replace only the built component; the record of what the rest was checked against stays."""
    record = site / CHECKED
    checked = record.read_bytes() if record.is_file() else None
    if (incoming / CHECKED).exists():
        raise RuntimeError(f'A component must not own /{CHECKED}')
    _overlay(site, incoming, component, first=first)
    if (record.read_bytes() if record.is_file() else None) != checked:
        raise RuntimeError(f'The assembled site lost /{CHECKED} of the content it keeps')


def _overlay(site: Path, incoming: Path, component: str, *, first: bool) -> None:
    """Replace only the built component in a disposable copy of the deployed site.

    The very first deployment starts from an empty site with the documentation, and the web app
    joins it next, so only the release components need both parts already deployed.
    """
    if not first and not (site / 'index.html').is_file():
        raise RuntimeError('The deployed base must contain documentation')
    if component in {'release', 'installers'} and not (site / 'webapp/index.html').is_file():
        raise RuntimeError('The deployed base must contain documentation and the web app')
    if component == 'docs':
        if not (incoming / 'index.html').is_file() or any(
            (incoming / name).exists()
            for name in ['webapp', 'repository', 'third-party', 'releases', 'SHA256SUMS']
        ):
            raise RuntimeError(
                'Documentation must have an index and must not own '
                '/webapp/, /repository/, /third-party/, /releases/ or /SHA256SUMS'
            )
        for child in site.iterdir():
            if child.name in {
                *('webapp', 'repository', 'third-party', 'releases', 'SHA256SUMS'),
                CHECKED,
            }:
                continue
            if child.is_dir() and not child.is_symlink():
                shutil.rmtree(child)
            else:
                child.unlink()
        shutil.copytree(incoming, site, dirs_exist_ok=True)
    elif component == 'wasm':
        shutil.rmtree(site / 'webapp', ignore_errors=True)
        subprocess.run(
            ['bash', str(Path(__file__).with_name('docs-webapp.sh')), str(incoming), str(site)],
            check=True,
        )
    elif component == 'release':
        overlay_release(site, incoming)
        check_feed_agreement(site)
    elif component == 'installers':
        overlay_installers(site, incoming)
        check_feed_agreement(site)
    else:
        raise ValueError('Unknown site component')
    check_package_index(site)


def check_package_index(site: Path) -> None:
    """Refuse a site whose Python index disagrees with the wheels it serves.

    The site serves the current release's wheels beside the index and links each relatively; every
    older version links its GitHub release asset. The wheels come with the documentation, so every
    other component keeps them and only a documentation build replaces them.
    """
    project = site / 'pypi/simple/easydiffraction'
    page = project / 'index.html'
    if not page.is_file():
        return
    wheel = re.compile(rf'easydiffraction-({PATTERN})-cp312-abi3-[a-z0-9_]+\.whl')
    release = re.compile(
        r'https://github\.com/enhantica/edi/releases/download/v(?P<version>[^/]+)/(?P<name>[^/]+)'
    )
    served, linked = {}, []
    for href, digest in re.findall(
        r'href="([^"#]+)#sha256=([a-f0-9]{64})"', page.read_text(encoding='utf-8')
    ):
        if match := release.fullmatch(href):
            name = wheel.fullmatch(match['name'])
            if name is None or name[1] != match['version']:
                raise RuntimeError(f'The package index links an unexpected release asset: {href}')
            linked.append(version_key(name[1]))
            continue
        name = wheel.fullmatch(href)
        if name is None:
            raise RuntimeError(f'The package index links an unexpected file: {href}')
        path = project / href
        if not path.is_file() or hashlib.sha256(path.read_bytes()).hexdigest() != digest:
            raise RuntimeError(f'The package index lists {href}, but the site does not serve it')
        served[href] = version_key(name[1])
    if len(set(served.values())) > 1:
        raise RuntimeError('The site serves wheels of more than one release')
    if served and any(version > next(iter(served.values())) for version in linked):
        raise RuntimeError('The site serves an older release than the index lists')
    unlisted = sorted(p.name for p in project.glob('*.whl') if p.name not in served)
    if unlisted:
        raise RuntimeError(
            'The site serves wheels its index does not list: ' + ', '.join(unlisted)
        )


def check_feed_agreement(site: Path) -> None:
    """Refuse a site whose platform repositories offer another version than their feed.

    The app reads the feed to show an update and the Maintenance Tool installs what the
    repository offers, so both must name the same version on every published platform. This
    holds whatever was published: calendar previews, recovered runs, stable releases, a
    diagnostic build or a single platform.
    """
    policy = json.loads(
        (Path(__file__).resolve().parents[2] / 'data/distribution.json').read_text(
            encoding='utf-8'
        )
    )
    for channel in ('testing', 'stable'):
        repositories = [
            site / policy['repository_paths'][channel].format(platform=platform)
            for platform in ('linux-x86_64', 'macos-arm64', 'windows-x86_64')
        ]
        repositories = [path for path in repositories if (path / 'Updates.xml').is_file()]
        if not repositories:
            continue
        feed = current_feed(site / 'releases', channel)
        if not feed.is_file():
            raise RuntimeError(f'The {channel} repositories have no update feed')
        releases = json.loads(feed.read_text(encoding='utf-8')).get('releases') or []
        if not releases:
            raise RuntimeError(f'The {channel} update feed lists no release')
        versions = [entry['version'] for entry in releases]
        advertised = versions[0] if channel == 'testing' else max(versions, key=version_key)
        for repository in repositories:
            document = ET.parse(repository / 'Updates.xml')  # noqa: S314 - qualified artifact
            offered = {item.findtext('Version') for item in document.findall('PackageUpdate')}
            if offered != {advertised}:
                raise RuntimeError(
                    f'The {channel} repository for {repository.name} offers '
                    f'{sorted(map(str, offered))}, but its feed advertises {advertised}'
                )


def current_feed(releases: Path, channel: str) -> Path:
    """The feed current apps read: <channel>-v2.json, or <channel>.json on a site from before it.

    Since edi ADR-0106 the old name holds the feed apps up to v2026.11.31 read (legacy_feed.py).
    """
    newer = releases / f'{channel}-v2.json'
    return newer if newer.is_file() else releases / f'{channel}.json'


def overlay_release(site: Path, incoming: Path) -> None:
    """Publish one release's Pages copy (tools/release/distribution.py) in one site deployment.

    The copy holds the component repositories, both update feeds, the package index with the
    current wheels, every release file under releases/<version>/ and SHA256SUMS. Pages keeps the
    current release only, so other versions' folders go.
    """
    expected = {'repository', 'releases', 'pypi', 'SHA256SUMS'}
    if {item.name for item in incoming.iterdir()} != expected:
        raise RuntimeError('Release publication requires the Pages copy of the distribution')
    feeds = [incoming / 'releases' / name for name in ('stable-v2.json', 'stable.json')]
    if any(
        feed.is_symlink() or not feed.is_file() or feed.stat().st_size > 1024 * 1024
        for feed in feeds
    ):
        raise RuntimeError('Release feeds must be bounded regular files')
    versions = [item for item in (incoming / 'releases').iterdir() if item.is_dir()]
    if len(versions) != 1:
        raise RuntimeError('The Pages copy must hold exactly one release folder')
    # The copy holds the stable repositories at their site paths; overlay_installers reads them by
    # channel and platform, keeping its rules for what a repository may replace.
    policy = json.loads((ROOT / 'data/distribution.json').read_text(encoding='utf-8'))
    with tempfile.TemporaryDirectory() as scratch:
        for platform in ('linux-x86_64', 'macos-arm64', 'windows-x86_64'):
            where = incoming / policy['repository_paths']['stable'].format(platform=platform)
            if where.is_dir():
                shutil.copytree(where, Path(scratch) / 'stable' / platform)
        overlay_installers(site, Path(scratch))
    (site / 'releases').mkdir(exist_ok=True)
    for old in (site / 'releases').iterdir():
        if old.is_dir() and not old.is_symlink():
            shutil.rmtree(old)
    shutil.copytree(versions[0], site / 'releases' / versions[0].name)
    for feed in feeds:
        shutil.copy2(feed, site / 'releases' / feed.name)
    shutil.rmtree(site / 'pypi', ignore_errors=True)
    shutil.copytree(incoming / 'pypi', site / 'pypi')
    shutil.copy2(incoming / 'SHA256SUMS', site / 'SHA256SUMS')


def refuse_undistributed(repository: Path) -> None:
    """An assistant is published only once its distribution is public (edi ADR-0108)."""
    names = {'claude_distribution': 'Claude', 'copilot_distribution': 'GitHub Copilot'}
    updates = (repository / 'Updates.xml').read_bytes()
    for component, setting in DISTRIBUTION_SETTINGS.items():
        if not component_distributed(component) and (
            (repository / component).exists() or component.encode() in updates
        ):
            raise RuntimeError(f'{names[setting]} is not distributed yet: {repository.name}')


def overlay_installers(site: Path, incoming: Path) -> None:
    """Replace complete platform repositories while retaining the other published platforms."""
    channels = list(incoming.iterdir())
    allowed = {'linux-x86_64', 'macos-arm64', 'windows-x86_64'}
    policy = json.loads(
        (Path(__file__).resolve().parents[2] / 'data/distribution.json').read_text(
            encoding='utf-8'
        )
    )
    repositories = []
    if not channels:
        raise RuntimeError('Installer input must contain a publication channel')
    for channel in channels:
        if (
            channel.name not in {'testing', 'stable'}
            or not channel.is_dir()
            or channel.is_symlink()
        ):
            raise RuntimeError('Installer input has an unknown publication channel')
        parts = [
            part
            for part in channel.iterdir()
            if not (channel.name == 'testing' and part.name == 'feed.json')
        ]
        if not parts or any(
            part.name not in allowed or not part.is_dir() or part.is_symlink() for part in parts
        ):
            raise RuntimeError('Installer input must contain known platform directories')
        for part in parts:
            if not (part / 'Updates.xml').is_file():
                raise RuntimeError(f'Installer repository is incomplete: {part.name}')
            refuse_undistributed(part)
            path = policy['repository_paths'][channel.name].format(platform=part.name)
            # A testing repository's large archives (voice input's) are its prerelease's assets,
            # never files on the site, which redirects them (edi ADR-0071).
            routed = asset_routed_files(part) if channel.name == 'testing' else set()
            repositories.append((part, site / path, routed))
    for part, target, routed in repositories:
        check_archive_identities(part, target, routed)
    for part, target, routed in repositories:
        shutil.copytree(
            part,
            target,
            dirs_exist_ok=True,
            ignore=lambda folder, names, part=part, routed=routed: [
                name
                for name in names
                if (Path(folder) / name).relative_to(part).as_posix() in routed
            ],
        )
        if routed:
            write_testing_redirects(target, part.name, policy)
    overlay_testing_feed(site, incoming / 'testing/feed.json')


def check_archive_identities(part: Path, target: Path, routed: set[str]) -> None:
    """An archive the site already holds under the same name must have the same bytes."""
    for source in part.rglob('*'):
        if source.is_symlink():
            raise RuntimeError('Installer repository must not contain symbolic links')
        relative = source.relative_to(part)
        if relative.as_posix() in routed:
            continue
        previous = target / relative
        mutable = relative.as_posix() in {
            'Updates.xml',
            'Updates.xml.sha1',
            'Updates.xml.sha256',
        }
        if source.is_file() and previous.exists() and not mutable:
            with source.open('rb') as new, previous.open('rb') as old:
                if (
                    hashlib.file_digest(new, 'sha256').digest()
                    != hashlib.file_digest(old, 'sha256').digest()
                ):
                    raise RuntimeError(f'Installer archive identity was reused: {relative}')


def write_testing_redirects(target: Path, platform: str, policy: dict) -> None:
    """The redirect rules that send the testing repository's routed archives to their assets.

    The same rules a stable repository's index carries (distribution.redirect_rules), for the
    testing path: an archive the site does not hold goes to the asset of the release its version
    names, the testing prerelease, which attaches it under component_asset's name.
    """
    from distribution import RULE_FILE, redirect_rules  # noqa: PLC0415 - only the installers step

    where = policy['repository_paths']['testing'].format(platform=platform).rstrip('/')
    (target / RULE_FILE).write_text(redirect_rules(where, platform), encoding='utf-8')


def overlay_testing_feed(site: Path, feed: Path) -> None:
    if not feed.exists():
        return
    if feed.is_symlink() or not feed.is_file() or feed.stat().st_size > 1024 * 1024:
        raise RuntimeError('Testing update feed must be a bounded regular file')
    current = json.loads(feed.read_text(encoding='utf-8'))
    if current.get('schema') != 'edi.preview-releases/1' or len(current['releases']) != 1:
        raise RuntimeError('Expected one testing release in the incoming feed')
    target = current_feed(site / 'releases', 'testing')
    if target.is_file():
        previous = json.loads(target.read_text(encoding='utf-8'))
        if previous.get('sequence') == current.get('sequence'):
            version = current['releases'][0]['version']
            if version_key(version) < version_key(previous['releases'][0]['version']):
                raise RuntimeError('Testing update feed cannot move backwards')
            current['releases'].extend(
                entry for entry in previous['releases'][:19] if entry['version'] != version
            )
        elif current.get('sequence') != 'calendar':
            raise RuntimeError('Testing update feed must use the calendar sequence')
    write_testing_feeds(site / 'releases', current)
    if current.get('sequence') == 'calendar' and len(current['releases']) >= 2:
        keep = {entry['version'] for entry in current['releases'][:2]}
        for platform in feed.parent.iterdir():
            if (platform / 'Updates.xml').is_file():
                trim_testing_archives(site / 'repository/testing' / platform.name, keep)


def write_testing_feeds(releases: Path, feed: dict) -> None:
    """testing-v2.json as merged, and testing.json for apps up to v2026.11.31 (edi ADR-0106).

    With a YY.N preview, testing.json carries its alias and is refused unless those apps' parser
    takes it (legacy_feed.py); without one it holds the old previews as before.
    """
    old = publishable(feed, testing=True) if has_new(feed) else serialize(legacy(feed))
    releases.mkdir(exist_ok=True)
    (releases / 'testing-v2.json').write_text(json.dumps(feed, indent=2) + '\n', encoding='utf-8')
    (releases / 'testing.json').write_bytes(old)


def trim_testing_archives(repository: Path, keep: set[str]) -> None:
    archive_name = re.compile(r'^([0-9]+(?:\.[0-9]+)+)[A-Za-z_-].*\.7z(?:\.sha1)?$')
    # The ids before edi ADR-0091 stay, so their old archives are trimmed too.
    packages = {
        'org.easydiffraction.app',
        'org.easydiffraction.app.assistant',
        'org.easydiffraction.app.claude',
        'org.easydiffraction.app.copilot',
        'org.easydiffraction.app.maintenancetool',
        'org.easydiffraction.app.voice',
        'org.easyscience.edi',
        'org.easyscience.edi.assistant',
        'org.easyscience.edi.maintenancetool',
    }
    for archive in repository.glob('*/*'):
        match = archive_name.fullmatch(archive.name)
        if (
            archive.parent.name in packages
            and match
            and match[1] not in keep
            and archive.is_file()
        ):
            archive.unlink()


def check_site_size(site: Path, limit: int = 1_000_000_000) -> int:
    """Keep the deployed site within the Pages size limit."""

    def measure():
        return sum(path.stat().st_size for path in site.rglob('*') if path.is_file())

    size = measure()
    if size > limit:
        for metadata in (site / 'repository/testing').glob('*/Updates.xml'):
            document = ET.parse(metadata)  # noqa: S314 - qualified Pages artifact
            versions = {item.findtext('Version') for item in document.findall('PackageUpdate')}
            if versions and None not in versions:
                trim_testing_archives(metadata.parent, versions)
        size = measure()
    if size > limit:
        raise RuntimeError(f'Assembled Pages site is too large: {size} bytes (limit {limit})')
    print(f'Assembled Pages site: {size} bytes')
    return size


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', required=True)
    parser.add_argument(
        '--component', choices=('docs', 'wasm', 'installers', 'release'), required=True
    )
    parser.add_argument('--incoming', type=Path, required=True)
    parser.add_argument('--site', type=Path, required=True)
    # The deployed site to keep the counterpart from, when it is not the last GitHub Pages
    # deployment: main publishes only to edi-sites and passes its deploy branch here (GitHub
    # Pages is the dev test site).
    parser.add_argument('--base', type=Path)
    args = parser.parse_args()
    if args.site.exists():
        raise RuntimeError('The site assembly destination must be fresh')
    if args.base is not None:
        if not args.base.is_dir():
            raise RuntimeError(f'The deployed site {args.base} is not a folder')
        print(f'Preserving the deployed site in {args.base}')
        shutil.copytree(args.base, args.site, ignore=shutil.ignore_patterns('.git', '.htaccess'))
        overlay_component(args.site, args.incoming, args.component)
        check_site_size(args.site)
        return
    response = subprocess.check_output(
        [
            'gh',
            'api',
            '--paginate',
            '--slurp',
            f'repos/{args.repo}/actions/artifacts?per_page=100',
        ],
        text=True,
    )
    artifacts = [artifact for page in json.loads(response) for artifact in page['artifacts']]

    def read_jobs(run, attempt):
        suffix = f'/attempts/{attempt}' if attempt else ''
        response = subprocess.check_output(
            [
                'gh',
                'api',
                '--paginate',
                '--slurp',
                f'repos/{args.repo}/actions/runs/{run}{suffix}/jobs?per_page=100',
            ],
            text=True,
        )
        return [job for page in json.loads(response) for job in page['jobs']]

    try:
        artifact = deployed_base(artifacts, read_jobs)
    except RuntimeError:
        # A repository that has never deployed Pages starts from an empty site; one that has
        # deployed before keeps the refusal, so a lost artifact never wipes the live site.
        if _ever_deployed(args.repo):
            raise
        print('No Pages deployment yet: starting from an empty site')
        args.site.mkdir(parents=True)
        overlay_component(args.site, args.incoming, args.component, first=True)
        check_site_size(args.site)
        return
    print(
        f'Preserving deployed site from run {artifact["workflow_run"]["id"]}, '
        f'artifact {artifact["id"]}'
    )
    with tempfile.TemporaryDirectory(prefix='edi-pages-') as folder:
        subprocess.run(
            [
                'gh',
                'run',
                'download',
                str(artifact['workflow_run']['id']),
                '--repo',
                args.repo,
                '--name',
                artifact['name'],
                '--dir',
                folder,
            ],
            check=True,
        )
        args.site.mkdir(parents=True)
        with tarfile.open(Path(folder) / 'artifact.tar') as archive:
            archive.extractall(args.site, filter='data')
    overlay_component(args.site, args.incoming, args.component)
    check_site_size(args.site)


if __name__ == '__main__':
    main()
