# SPDX-License-Identifier: BSD-3-Clause
"""Release, preview and Pages consumers of the per-platform component repositories."""

import hashlib
import importlib.util
import json
import sys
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
PAGES = module(Path('tools/ci/pages_update.py'))
APP = 'org.easydiffraction.app'
ASSISTANT = 'org.easydiffraction.app.assistant'
CLAUDE = 'org.easydiffraction.app.claude'
COPILOT = 'org.easydiffraction.app.copilot'
MAINTENANCE = 'org.easydiffraction.app.maintenancetool'
# Voice input, its own component in every release repository (edi ADR-0107, ADR-0111).
VOICE = 'org.easydiffraction.app.voice'
# The assistant components a public repository holds while Claude and Copilot stay internal.
ASSISTANTS = (ASSISTANT,)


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
        ('macos-arm64', {APP, *ASSISTANTS, VOICE, MAINTENANCE}),
        ('linux-x86_64', {APP, *ASSISTANTS, VOICE, MAINTENANCE}),
        ('windows-x86_64', {APP, *ASSISTANTS, VOICE, MAINTENANCE}),
    ],
)
def test_release_admits_exactly_each_platform_component_set(tmp_path, platform, names):
    folder = repository(tmp_path / 'repository', dict.fromkeys(names, '2026.11.3'))
    PROMOTE.validate_repository(folder, '2026.11.3', expected=PROMOTE.component_names(platform))


# Linux's tool component carries the tool's runtime (ADR-0109).
@pytest.mark.parametrize('platform', ['macos-arm64', 'linux-x86_64', 'windows-x86_64'])
def test_release_refuses_a_platform_without_its_maintenance_component(tmp_path, platform):
    folder = repository(tmp_path / 'r', dict.fromkeys([APP, *ASSISTANTS, VOICE], '2026.11.3'))
    with pytest.raises(ValueError, match='does not match'):
        PROMOTE.validate_repository(
            folder, '2026.11.3', expected=PROMOTE.component_names(platform)
        )


def test_release_refuses_a_maintenance_component_of_another_version(tmp_path):
    versions = {
        APP: '2026.11.3',
        ASSISTANT: '2026.11.3',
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
        tmp_path / 'r', dict.fromkeys([APP, *ASSISTANTS, VOICE, MAINTENANCE], '2026.11.3')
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
        ('macos-arm64', {APP, *ASSISTANTS, VOICE, MAINTENANCE}, True),
        ('linux-x86_64', {APP, *ASSISTANTS, VOICE, MAINTENANCE}, True),
        ('linux-x86_64', {APP, *ASSISTANTS, VOICE}, False),
        ('windows-x86_64', {APP, *ASSISTANTS, VOICE, MAINTENANCE}, True),
        ('windows-x86_64', {APP, *ASSISTANTS, VOICE}, False),
        ('windows-x86_64', {APP, *ASSISTANTS, MAINTENANCE}, False),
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


def test_the_committed_setting_keeps_claude_and_copilot_internal():
    policy = json.loads((ROOT / 'data/distribution.json').read_text())
    assert policy['claude_distribution'] == 'internal'
    assert policy['copilot_distribution'] == 'internal'
    assert CLAUDE not in PROMOTE.component_names('linux-x86_64')
    assert COPILOT not in PROMOTE.component_names('linux-x86_64')


@pytest.mark.parametrize('provider', [CLAUDE, COPILOT])
@pytest.mark.parametrize('platform', ['macos-arm64', 'linux-x86_64', 'windows-x86_64'])
def test_release_refuses_a_provider_while_its_distribution_is_internal(
    tmp_path, platform, provider
):
    names = set(PROMOTE.component_names(platform)) | {provider}
    folder = repository(tmp_path / 'r', dict.fromkeys(names, '2026.11.3'))
    with pytest.raises(ValueError, match='does not match'):
        PROMOTE.validate_repository(
            folder, '2026.11.3', expected=PROMOTE.component_names(platform)
        )


@pytest.mark.parametrize(('provider', 'label'), [(CLAUDE, 'Claude'), (COPILOT, 'GitHub Copilot')])
def test_pages_refuses_a_provider_while_its_distribution_is_internal(tmp_path, provider, label):
    incoming = tmp_path / 'incoming'
    repository(
        incoming / 'testing/linux-x86_64', dict.fromkeys([APP, *ASSISTANTS, provider], '26.17')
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


FULL = {APP, *ASSISTANTS, VOICE, MAINTENANCE}


def test_testing_site_keeps_voice_archives_on_the_prerelease(tmp_path):
    # The testing channel serves voice input's large archive from its prerelease, as stable serves
    # every archive (ADR-0071): the site gets the small files and the rule redirecting the archive.
    incoming = tmp_path / 'incoming'
    platform = 'linux-x86_64'
    repository(incoming / 'testing' / platform, dict.fromkeys(FULL, '26.17'))
    site = tmp_path / 'site'
    PAGES.overlay_installers(site, incoming)
    served = site / 'repository/testing' / platform
    assert not (served / VOICE / '26.17content.7z').exists(), 'The archive stays off the site'
    assert (served / VOICE / '26.17content.7z.sha1').is_file(), 'Its checksum is served'
    assert (served / VOICE / '26.17meta.7z').is_file(), 'Its metadata is served'
    assert (served / APP / '26.17content.7z').is_file(), 'Other archives stay on the site'
    distribution = module(Path('tools/release/distribution.py'))
    rules = (served / distribution.RULE_FILE).read_text()
    assert distribution.redirected(
        rules, f'repository/testing/{platform}/{VOICE}/26.17content.7z'
    ) == (
        'https://github.com/enhantica/edi/releases/download/v26.17/'
        + PROMOTE.component_asset(platform, VOICE, '26.17', 'content.7z')
    ), 'The rule sends it to the prerelease asset of the same name'


@pytest.mark.parametrize(('component', 'accepted'), [(VOICE, True), (APP, False)])
def test_preview_recovery_admits_only_voice_over_the_pushed_limit(tmp_path, component, accepted):
    preview, delivery, components, version, commit = preview_delivery(
        tmp_path, 'macos-arm64', FULL
    )
    archive = components / 'testing/macos-arm64' / component / f'{version}content.7z'
    with archive.open('r+b') as file:
        file.truncate(preview.PUSHED_ARCHIVE_LIMIT + 1)
    (archive.parent / f'{archive.name}.sha1').write_text(sha1(archive) + '\n')
    output = tmp_path / 'output'
    output.mkdir()
    if accepted:
        preview.copy_preview(delivery, components, output, 'macos-arm64', version, commit)
    else:
        with pytest.raises(ValueError, match='limit'):
            preview.copy_preview(delivery, components, output, 'macos-arm64', version, commit)


def test_prerelease_attaches_voice_archives_by_their_asset_name(tmp_path):
    draft = module(Path('tools/release/preview_draft.py'))
    platform, version = 'windows-x86_64', '2026.11.3'
    folder = repository(tmp_path / 'repository', dict.fromkeys(FULL, version))
    delivery = tmp_path / 'delivery'
    delivery.mkdir()
    PROMOTE.pack_components(
        folder, delivery / PROMOTE.components_name(version, platform, 'testing')
    )
    attached = draft.routed_archives(delivery, version, platform)
    assert [path.name for path, _ in attached] == [
        PROMOTE.component_asset(platform, VOICE, version, 'content.7z')
    ], 'Only voice input is routed, under the name the redirect asks for'
    assert attached[0][0].read_bytes() == (folder / VOICE / f'{version}content.7z').read_bytes()
