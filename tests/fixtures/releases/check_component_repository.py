# SPDX-License-Identifier: BSD-3-Clause
"""Release, preview and Pages consumers of the per-platform component repositories."""

import hashlib
import importlib.util
import json
import shutil
import sys
import tarfile
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools/release'))


def module(path):
    spec = importlib.util.spec_from_file_location(path.stem, ROOT / path)
    result = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(result)
    return result


PROMOTE = module(Path('tools/release/promote.py'))
DISTRIBUTION = module(Path('tools/release/distribution.py'))
PAGES = module(Path('tools/ci/pages_update.py'))
APP = 'org.easydiffraction.app'
ASSISTANT = 'org.easydiffraction.app.assistant'
CLAUDE = 'org.easydiffraction.app.claude'
COPILOT = 'org.easydiffraction.app.copilot'
MAINTENANCE = 'org.easydiffraction.app.maintenancetool'
# Voice input, its own component in every release repository (edi ADR-0107, ADR-0111).
VOICE = 'org.easydiffraction.app.voice'
# The assistant components a stable repository holds since Claude and Copilot are public (26.18),
# and a testing one, which no route serves their archives from (edi ADR-0108).
STABLE_ASSISTANTS = (ASSISTANT, CLAUDE, COPILOT)
TESTING_ASSISTANTS = (ASSISTANT,)


def sha1(path):
    return hashlib.sha1(path.read_bytes()).hexdigest()  # noqa: S324 - the framework's own checksum


def repository(folder, versions):
    """Write a repository in repogen's layout: one data archive and one metadata archive each."""
    updates = []
    for name, version in versions.items():
        component = folder / name
        component.mkdir(parents=True)
        data = component / f'{version}content.7z'
        data.write_bytes(f'{name} data'.encode())
        (component / f'{version}content.7z.sha1').write_text(sha1(data) + '\n')
        meta = component / f'{version}meta.7z'
        meta.write_bytes(f'{name} metadata'.encode())
        updates.append(
            f'<PackageUpdate><Name>{name}</Name><Version>{version}</Version>'
            f'<DownloadableArchives>content.7z</DownloadableArchives>'
            f'<SHA1>{sha1(meta)}</SHA1></PackageUpdate>'
        )
    (folder / 'Updates.xml').write_text('<Updates>' + ''.join(updates) + '</Updates>')
    return folder


@pytest.mark.parametrize(
    ('platform', 'names'),
    [
        ('macos-arm64', {APP, *STABLE_ASSISTANTS, VOICE, MAINTENANCE}),
        ('linux-x86_64', {APP, *STABLE_ASSISTANTS, VOICE, MAINTENANCE}),
        ('windows-x86_64', {APP, *STABLE_ASSISTANTS, VOICE, MAINTENANCE}),
    ],
)
def test_release_admits_exactly_each_platform_component_set(tmp_path, platform, names):
    folder = repository(tmp_path / 'repository', dict.fromkeys(names, '2026.11.3'))
    PROMOTE.validate_repository(folder, '2026.11.3', expected=PROMOTE.component_names(platform))


# Linux's tool component carries the tool's runtime (ADR-0109).
@pytest.mark.parametrize('platform', ['macos-arm64', 'linux-x86_64', 'windows-x86_64'])
def test_release_refuses_a_platform_without_its_maintenance_component(tmp_path, platform):
    folder = repository(
        tmp_path / 'r', dict.fromkeys([APP, *STABLE_ASSISTANTS, VOICE], '2026.11.3')
    )
    with pytest.raises(ValueError, match='does not match'):
        PROMOTE.validate_repository(
            folder, '2026.11.3', expected=PROMOTE.component_names(platform)
        )


def test_release_refuses_a_maintenance_component_of_another_version(tmp_path):
    versions = {
        APP: '2026.11.3',
        **dict.fromkeys(STABLE_ASSISTANTS, '2026.11.3'),
        VOICE: '2026.11.3',
        MAINTENANCE: '4.11.0',
    }
    folder = repository(tmp_path / 'r', versions)
    with pytest.raises(ValueError, match='does not match'):
        PROMOTE.validate_repository(
            folder, '2026.11.3', expected=PROMOTE.component_names('macos-arm64')
        )


@pytest.mark.parametrize('archive', ['2026.11.3content.7z', '2026.11.3meta.7z'])
def test_release_refuses_a_corrupt_maintenance_archive(tmp_path, archive):
    folder = repository(
        tmp_path / 'r', dict.fromkeys([APP, *STABLE_ASSISTANTS, VOICE, MAINTENANCE], '2026.11.3')
    )
    (folder / MAINTENANCE / archive).write_bytes(b'changed after repogen')
    with pytest.raises(ValueError, match='checksum differs'):
        PROMOTE.validate_repository(
            folder, '2026.11.3', expected=PROMOTE.component_names('macos-arm64')
        )


def preview_delivery(tmp_path, platform, names):
    """A qualified preview delivery for copy_preview, with the policy's own repository URL."""
    preview = module(Path('tools/release/preview.py'))
    policy = json.loads((ROOT / 'data/distribution.json').read_text())
    version, commit = '2026.11.3', 'a' * 40
    delivery = tmp_path / 'delivery'
    delivery.mkdir()
    name = PROMOTE.installer_name(version, platform, 'online')
    (delivery / name).write_bytes(b'installer')
    url = policy['primary_base'] + policy['repository_paths']['testing'].format(platform=platform)
    metadata = {
        'download': name,
        'download_sha256': hashlib.sha256(b'installer').hexdigest(),
        'version': version,
        'platform': platform,
        'kind': 'online',
        'edi_commit': commit,
        'repository_url': url,
    }
    (delivery / 'installer.json').write_text(json.dumps(metadata))
    (delivery / 'build-inputs.json').write_text(json.dumps({'edi_commit': commit}))
    (delivery / 'qualification.json').write_text(
        json.dumps({'passed': True, 'smoke': {'passed': True}})
    )
    components = tmp_path / 'components'
    repository(components / 'testing' / platform, dict.fromkeys(names, version))
    return preview, delivery, components, version, commit


@pytest.mark.parametrize(
    ('platform', 'names', 'accepted'),
    [
        ('macos-arm64', {APP, MAINTENANCE}, True),
        ('macos-arm64', {APP, *TESTING_ASSISTANTS, MAINTENANCE}, True),
        ('linux-x86_64', {APP, *TESTING_ASSISTANTS, MAINTENANCE}, True),
        ('linux-x86_64', {APP, *TESTING_ASSISTANTS}, False),
        ('windows-x86_64', {APP, *TESTING_ASSISTANTS, MAINTENANCE}, True),
        ('windows-x86_64', {APP, *TESTING_ASSISTANTS}, False),
        # A testing repository never lists voice input, Claude or Copilot: no route serves their
        # archives there.
        ('macos-arm64', {APP, *TESTING_ASSISTANTS, VOICE, MAINTENANCE}, False),
        ('linux-x86_64', {APP, *TESTING_ASSISTANTS, CLAUDE, MAINTENANCE}, False),
        ('windows-x86_64', {APP, *TESTING_ASSISTANTS, COPILOT, MAINTENANCE}, False),
    ],
)
def test_preview_recovery_admits_the_maintenance_component_on_every_platform(
    tmp_path, platform, names, accepted
):
    preview, delivery, components, version, commit = preview_delivery(tmp_path, platform, names)
    output = tmp_path / 'output'
    output.mkdir()
    if accepted:
        preview.copy_preview(delivery, components, output, platform, version, commit)
        assert {
            item.name for item in (output / 'components/testing' / platform).iterdir()
        } >= names
    else:
        with pytest.raises(ValueError, match='Unknown preview component set'):
            preview.copy_preview(delivery, components, output, platform, version, commit)


def test_pages_trims_old_maintenance_archives_with_the_app(tmp_path):
    folder = tmp_path / 'macos-arm64'
    for version in ['2026.11.1', '2026.11.3']:
        for name in [APP, MAINTENANCE]:
            (folder / name).mkdir(parents=True, exist_ok=True)
            (folder / name / f'{version}content.7z').write_bytes(b'data')
    PAGES.trim_testing_archives(folder, {'2026.11.3'})
    for name in [APP, MAINTENANCE]:
        assert [path.name for path in (folder / name).iterdir()] == ['2026.11.3content.7z']


def test_the_committed_setting_ships_claude_and_copilot_in_stable_repositories():
    policy = json.loads((ROOT / 'data/distribution.json').read_text())
    assert policy['claude_distribution'] == 'public'
    assert policy['copilot_distribution'] == 'public'
    for provider in (CLAUDE, COPILOT):
        assert provider in PROMOTE.component_names('linux-x86_64')
        assert provider not in PROMOTE.component_names('linux-x86_64', 'testing')


def identity(text):
    return hashlib.sha256(text.encode()).hexdigest()


def test_first_test_build_publishes_only_the_testing_components(tmp_path):
    platform, version = 'linux-x86_64', '26.18.1'
    names = {APP, *TESTING_ASSISTANTS, MAINTENANCE}
    candidate = repository(tmp_path / 'candidate', dict.fromkeys(names, version))
    identities = {name: identity(name) for name in names}

    def fetch(*_args):
        pytest.fail('A first build without a predecessor must only use its qualified repository')

    entries = PROMOTE.publish_components(
        candidate,
        platform,
        version,
        {'component_identities': identities},
        None,
        fetch,
        channel='testing',
    )
    assert set(entries) == names
    assert {entry['version'] for entry in entries.values()} == {version}

    where = f'repository/testing/{platform}'
    published, index = tmp_path / 'release', tmp_path / 'index'
    published.mkdir()
    DISTRIBUTION.attach_components(
        candidate, where, platform, version, published, index, frozenset({version})
    )
    asset = f'component-{platform}-{APP}-{version}content.7z'
    assert (published / asset).is_file()
    rules = (index / DISTRIBUTION.RULE_FILE).read_text(encoding='utf-8')
    assert DISTRIBUTION.redirected(rules, f'{where}/{APP}/{version}content.7z') == (
        f'https://github.com/enhantica/edi-test-builds/releases/download/v{version}/{asset}'
    )
    assert DISTRIBUTION.redirected(rules, f'{where}/{APP}/{version}content.7z.sha1') is None
    assert DISTRIBUTION.redirected(rules, f'{where}/{APP}/26.18.2content.7z') is None


def first_stable_release_with_both_providers(tmp_path, identities):
    """Publish 26.18's Linux repository after 26.17, whose record and index lack both providers."""
    platform, earlier, version = 'linux-x86_64', '26.17', '26.18'
    before = [APP, ASSISTANT, VOICE, MAINTENANCE]
    index = repository(tmp_path / 'index' / platform, dict.fromkeys(before, earlier))
    packed = tmp_path / f'repoindex-stable-{platform}.tar.gz'
    with tarfile.open(packed, 'w:gz') as archive:
        archive.add(index, arcname=f'repository/{platform}')
    previous = {
        'schema': PROMOTE.RECORD_SCHEMA,
        'version': earlier,
        'platforms': {
            platform: {
                name: {
                    'version': earlier,
                    'identity': identity(name),
                    'archives': [PROMOTE.component_asset(platform, name, earlier, 'content.7z')],
                }
                for name in before
            }
        },
    }
    fetched = []

    def fetch(tag, name, folder):
        fetched.append((tag, name))
        if name == packed.name:
            shutil.copy2(packed, folder / name)
        else:
            component = next(c for c in before if name.endswith(f'-{c}-{earlier}content.7z'))
            (folder / name).write_bytes((index / component / f'{earlier}content.7z').read_bytes())

    candidate = repository(
        tmp_path / 'candidate', dict.fromkeys([*before, CLAUDE, COPILOT], version)
    )
    entries = PROMOTE.publish_components(
        candidate, platform, version, {'component_identities': identities}, previous, fetch
    )
    return entries, fetched


def test_the_first_stable_release_with_claude_and_copilot_publishes_them_and_reuses_the_rest(
    tmp_path,
):
    names = [APP, ASSISTANT, VOICE, MAINTENANCE, CLAUDE, COPILOT]
    # The app's inputs did not change since 26.17; everything else was rebuilt.
    identities = {name: identity(name if name == APP else f'{name} 26.18') for name in names}
    entries, fetched = first_stable_release_with_both_providers(tmp_path, identities)
    assert set(entries) == set(names)
    assert entries[APP]['version'] == '26.17'
    for provider in (CLAUDE, COPILOT):
        assert entries[provider] == {
            'version': '26.18',
            'identity': identities[provider],
            'archives': [PROMOTE.component_asset('linux-x86_64', provider, '26.18', 'content.7z')],
        }
    app_asset = PROMOTE.component_asset('linux-x86_64', APP, '26.17', 'content.7z')
    assert sorted(fetched) == [
        ('v26.17', app_asset),
        ('v26.17', 'repoindex-stable-linux-x86_64.tar.gz'),
    ]


@pytest.mark.parametrize('provider', [CLAUDE, COPILOT])
def test_a_stable_candidate_without_a_provider_identity_is_refused(tmp_path, provider):
    names = [APP, ASSISTANT, VOICE, MAINTENANCE, CLAUDE, COPILOT]
    identities = {name: identity(f'{name} 26.18') for name in names if name != provider}
    with pytest.raises(ValueError, match="does not name each component's identity"):
        first_stable_release_with_both_providers(tmp_path, identities)


@pytest.mark.parametrize('provider', [CLAUDE, COPILOT])
@pytest.mark.parametrize('platform', ['macos-arm64', 'linux-x86_64', 'windows-x86_64'])
def test_release_refuses_a_provider_while_its_distribution_is_internal(
    tmp_path, monkeypatch, platform, provider
):
    # The provider as an internal setting leaves it out of the release's component set.
    monkeypatch.setattr(PROMOTE, 'APP_COMPONENTS', PROMOTE.APP_COMPONENTS - {provider})
    names = set(PROMOTE.component_names(platform)) | {provider}
    folder = repository(tmp_path / 'r', dict.fromkeys(names, '2026.11.3'))
    with pytest.raises(ValueError, match='does not match'):
        PROMOTE.validate_repository(
            folder, '2026.11.3', expected=PROMOTE.component_names(platform)
        )


@pytest.mark.parametrize(('provider', 'label'), [(CLAUDE, 'Claude'), (COPILOT, 'GitHub Copilot')])
def test_pages_refuses_a_provider_while_its_distribution_is_internal(
    tmp_path, monkeypatch, provider, label
):
    monkeypatch.setattr(PAGES, 'component_distributed', lambda component: component != provider)
    incoming = tmp_path / 'incoming'
    repository(
        incoming / 'testing/linux-x86_64',
        dict.fromkeys([APP, *TESTING_ASSISTANTS, provider], '26.17'),
    )
    with pytest.raises(RuntimeError, match=f'{label} is not distributed'):
        PAGES.overlay_installers(tmp_path / 'site', incoming)


def test_pages_trims_old_provider_archives(tmp_path):
    folder = tmp_path / 'linux-x86_64'
    for version in ['26.16', '26.17']:
        for name in [CLAUDE, COPILOT]:
            (folder / name).mkdir(parents=True, exist_ok=True)
            (folder / name / f'{version}content.7z').write_bytes(b'data')
    PAGES.trim_testing_archives(folder, {'26.17'})
    for name in [CLAUDE, COPILOT]:
        assert [path.name for path in (folder / name).iterdir()] == ['26.17content.7z']


@pytest.mark.parametrize('platform', ['linux-x86_64', 'macos-arm64', 'windows-x86_64'])
def test_only_stable_repositories_list_voice(platform):
    assert VOICE in PROMOTE.component_names(platform), 'A stable repository carries voice input'
    assert VOICE not in PROMOTE.component_names(platform, 'testing'), (
        'A testing repository withholds voice input'
    )


@pytest.mark.parametrize(('names', 'accepted'), [({VOICE}, False), (set(), True)])
def test_testing_prerelease_refuses_a_repository_listing_voice(tmp_path, names, accepted):
    platform, version = 'linux-x86_64', '2026.11.3'
    folder = repository(
        tmp_path / 'repository',
        dict.fromkeys({APP, *TESTING_ASSISTANTS, MAINTENANCE, *names}, version),
    )
    delivery = tmp_path / 'delivery'
    delivery.mkdir()
    PROMOTE.pack_components(
        folder, delivery / PROMOTE.components_name(version, platform, 'testing')
    )
    validate = PROMOTE.components_validator('testing')
    if accepted:
        assert validate(delivery, version, 'a' * 40, platform) is not None
    else:
        with pytest.raises(ValueError, match='does not match'):
            validate(delivery, version, 'a' * 40, platform)
