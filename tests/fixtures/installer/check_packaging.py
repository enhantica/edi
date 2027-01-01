# SPDX-License-Identifier: BSD-3-Clause
"""Offline boundary checks for the native installer tool."""

import importlib.util
import io
import json
import os
import plistlib
import re
import shutil
import subprocess
import sys
import tarfile
import tomllib
import zipfile
from pathlib import Path
from unittest import mock

import pytest
from defusedxml import ElementTree

SPEC = importlib.util.spec_from_file_location(
    'installer_package', Path(__file__).resolve().parents[3] / 'tools/installer/package.py'
)
PACKAGE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PACKAGE)

AUDIT_SPEC = importlib.util.spec_from_file_location(
    'installer_audit', PACKAGE.ROOT / 'tools/installer/audit.py'
)
AUDIT = importlib.util.module_from_spec(AUDIT_SPEC)
AUDIT_SPEC.loader.exec_module(AUDIT)


def test_manifest_preserves_relative_links(tmp_path):
    (tmp_path / 'real').write_bytes(b'library')
    (tmp_path / 'link').symlink_to('real')
    manifest = PACKAGE.payload_manifest(tmp_path)
    assert manifest['link'] == {'link': 'real'}, 'Manifest preserves relative links.'
    assert manifest['real']['sha256'] == PACKAGE.sha256(tmp_path / 'real'), (
        'Manifest preserves relative links.'
    )


@pytest.mark.parametrize('target', ['../elsewhere', '/etc/passwd', 'missing'])
def test_manifest_refuses_escaping_or_broken_links(tmp_path, target):
    (tmp_path / 'link').symlink_to(target)
    with pytest.raises(RuntimeError, match='link'):
        PACKAGE.payload_manifest(tmp_path)


def test_manifest_refuses_empty_stage(tmp_path):
    with pytest.raises(RuntimeError, match='empty'):
        PACKAGE.payload_manifest(tmp_path)


def test_clean_environment_removes_developer_paths(tmp_path):
    with mock.patch.dict(
        os.environ,
        {
            'LD_LIBRARY_PATH': '/developer/lib',
            'DYLD_LIBRARY_PATH': '/developer/lib',
            'QML_IMPORT_PATH': '/developer/qml',
            'QT_PLUGIN_PATH': '/developer/plugins',
            'EDI_CODEX_DEVELOPMENT_EXECUTABLE': '/developer/codex',
            'PYTHONPATH': '/developer/python',
            'CONDA_PREFIX': '/developer/env',
            'PIXI_PROJECT_ROOT': '/developer/project',
        },
    ):
        env = PACKAGE.clean_environment(tmp_path)
    assert not any('/developer' in value for value in env.values()), (
        'Clean environment removes developer paths.'
    )
    assert env['CODEX_HOME'] == str(tmp_path / 'codex'), (
        'Clean environment removes developer paths.'
    )
    assert env['HOME'] == str(tmp_path), 'Clean environment removes developer paths.'


@pytest.mark.parametrize(
    'output',
    [
        'libQt6Core.so.6 => /developer/env/lib/libQt6Core.so.6 (0x123)',
        'libQt6Core.so.6 => not found',
    ],
)
def test_dependency_check_refuses_missing_or_external_library(tmp_path, output):
    (tmp_path / 'app').write_bytes(b'\x7fELFpayload')
    result = subprocess.CompletedProcess([], 0, output, '')
    with (
        mock.patch.object(PACKAGE.subprocess, 'run', return_value=result),
        pytest.raises(RuntimeError, match='dependency'),
    ):
        PACKAGE.check_linux_dependencies(tmp_path, {})


def test_dependency_check_allows_packaged_and_system_libraries(tmp_path):
    (tmp_path / 'app').write_bytes(b'\x7fELFpayload')
    result = subprocess.CompletedProcess(
        [],
        0,
        f'libQt6Core.so.6 => {tmp_path}/libQt6Core.so.6 (0x123)\n'
        'libc.so.6 => /usr/lib/libc.so.6 (0x456)',
        '',
    )
    with mock.patch.object(PACKAGE.subprocess, 'run', return_value=result):
        assert 'app' in PACKAGE.check_linux_dependencies(tmp_path, {}), (
            'Dependency check allows packaged and system libraries.'
        )


def test_installer_workspace_preserves_the_app_toolchain_pins():
    root = Path(__file__).resolve().parents[3]
    app = tomllib.loads((root / 'pixi.toml').read_text(encoding='utf-8'))['feature']['app']
    installer = tomllib.loads((root / 'tools/installer/pixi.toml').read_text(encoding='utf-8'))
    for module in ['qt6-main', 'qt6-graphs', 'qt6-quick3d', 'libvulkan-headers']:
        assert installer['dependencies'][module] == app['dependencies'][module], (
            'Installer workspace preserves the app toolchain pins.'
        )
    for platform in ['linux-64', 'osx-arm64']:
        for name, specification in app['target'][platform]['dependencies'].items():
            assert installer['target'][platform]['dependencies'][name] == specification, (
                'Installer workspace preserves the app toolchain pins.'
            )


@pytest.mark.parametrize('version', ['../escape', '2026.11.0\n', '1;command', ''])
def test_invalid_version_cannot_escape_installer_output(tmp_path, version):
    with pytest.raises(RuntimeError, match='numeric components'):
        PACKAGE.package_app(tmp_path, tmp_path, tmp_path / 'output', version)
    assert not (tmp_path / 'output').exists(), 'Invalid version cannot escape installer output.'


@pytest.mark.parametrize(('channel', 'prefix'), [('stable', ''), ('testing', 'testing/')])
def test_installers_list_only_the_download_host(channel, prefix):
    # The Pages site keeps the feeds but no repository (edi ADR-0071).
    tail = f'repository/{prefix}{PACKAGE.PLATFORM_ID}/'
    assert PACKAGE.repository_urls(channel) == (f'https://download.easydiffraction.org/{tail}',), (
        'Installers list only the download host as their repository.'
    )


@pytest.mark.parametrize(('channel', 'prefix'), [('stable', ''), ('testing', 'testing/')])
def test_mirror_is_enabled_only_for_production(tmp_path, channel, prefix):
    config, meta = tmp_path / 'config', tmp_path / 'meta'
    config.mkdir()
    meta.mkdir()
    tail = f'repository/{prefix}{PACKAGE.PLATFORM_ID}/'
    urls = (*PACKAGE.repository_urls(channel), f'https://mirror.example.org/{tail}')
    PACKAGE.write_metadata(
        config, meta, '2026.11.0', urls[0], urls[1:], enable_mirrors=channel == 'stable'
    )
    xml = ElementTree.parse(config / 'config.xml')
    repositories = xml.findall('RemoteRepositories/Repository')
    assert repositories[0].findtext('Enabled') == '1', 'Mirror is enabled only for production.'
    assert repositories[0].findtext('Url') == f'https://download.easydiffraction.org/{tail}', (
        'Mirror is enabled only for production.'
    )
    assert repositories[1].findtext('Url') == f'https://mirror.example.org/{tail}', (
        'Mirror is enabled only for production.'
    )
    assert repositories[1].find('DisplayName') is None, 'Mirror is enabled only for production.'
    assert repositories[1].findtext('Enabled') == ('1' if channel == 'stable' else '0'), (
        'Mirror is enabled only for production.'
    )


@pytest.mark.parametrize('system', ['linux', 'macos', 'windows'])
def test_the_linux_app_brings_the_tool_component_with_an_update(tmp_path, monkeypatch, system):
    # An update offers only installed components, but adds a missing dependency of one it updates;
    # Linux installations from before ADR-0109 have no tool component, which now holds the runtime.
    monkeypatch.setattr(PACKAGE, 'SYSTEM', system)
    config, meta = tmp_path / 'config', tmp_path / 'meta'
    config.mkdir()
    meta.mkdir()
    PACKAGE.write_metadata(config, meta, '26.18', None, [], enable_mirrors=False)
    dependencies = ElementTree.parse(meta / 'package.xml').findtext('Dependencies')
    expected = PACKAGE.MAINTENANCE_COMPONENT if system == 'linux' else None
    assert dependencies == expected, 'Only the Linux app component depends on the tool component'


def copy_bundles(command, **_):
    # Stands in for the subprocess so the macOS tool component gets its copied bundle.
    if command[0] == 'ditto':
        shutil.copytree(command[1], command[2], symlinks=True)
    # binarycreator's macOS bundle has the property list that the packaging renames.
    if Path(command[0]).name.startswith('binarycreator') and str(command[-1]).endswith('.app'):
        info = Path(command[-1]) / 'Contents/Info.plist'
        info.parent.mkdir(parents=True)
        info.write_bytes(plistlib.dumps({}))
    # lrelease writes the compiled text, which the packaging compares with the committed file.
    if '-qm' in command:
        shutil.copy2(PACKAGE.ROOT / 'tools/installer/ifw_en.qm', command[command.index('-qm') + 1])


def assert_initial_channel(output: Path, channel: str) -> None:
    app = output / 'source/packages' / PACKAGE.APP_COMPONENT
    assert not (app / 'data/update-channel.txt').exists()
    assert not (app / 'data/update-channel.ini').exists()
    controller = (output / 'source/config/Installer.qs').read_text(encoding='utf-8')
    component = (app / 'meta/installscript.qs').read_text(encoding='utf-8')
    assert f'var FRESH_CHANNEL = "{channel}";' in component
    shared = (PACKAGE.ROOT / 'tools/installer/update_channel.qs').read_text(encoding='utf-8')
    assert shared in controller and shared in component
    assert f'var testingIsDefault = {str(channel == "testing").lower()};' in controller
    assistant = (
        output / 'source/packages' / PACKAGE.ASSISTANT_COMPONENT / 'meta/assistantscript.qs'
    ).read_text(encoding='utf-8')
    for name, script in (('controller', controller), ('assistant', assistant)):
        assert 'var componentRows = ' in script, f'The {name} script carries the component list.'
        # A comment of the stylesheet explains the placeholders as @NAME@.
        assert not set(re.findall(r'@[A-Za-z_]+@', script)) - {'@NAME@'}, (
            f'Packaging fills every placeholder of the {name} script.'
        )


@pytest.mark.parametrize('channel', ['stable', 'testing'])
@pytest.mark.parametrize('internal', [False, True], ids=['public', 'internal'])
def test_offline_installer_retains_default_update_repositories(  # noqa: PLR0914 - one installer, checked whole
    tmp_path, channel, internal, monkeypatch
):
    monkeypatch.delenv('EDI_CODESIGN', raising=False)
    stage = tmp_path / 'stage'
    marker = stage / (
        'EasyDiffraction.app/Contents/MacOS/EasyDiffraction'
        if PACKAGE.SYSTEM == 'macos'
        else 'bin/EasyDiffraction' + PACKAGE.SUFFIX
    )
    marker.parent.mkdir(parents=True)
    marker.write_text('application marker')
    for runtime in ('codex', 'claude', 'copilot'):
        assistant = stage / 'libexec/edi' / runtime / 'assistant.txt'
        assistant.parent.mkdir(parents=True)
        assistant.write_text(runtime, encoding='utf-8')
    if channel == 'stable':
        (stage / 'build-inputs.json').write_text(json.dumps({'release_history_sha256': 'fixture'}))
    archive = tmp_path / 'installer.zip'
    archive.write_bytes(b'archive fixture')
    runtime = installer_runtime(tmp_path)
    output = tmp_path / 'output'
    with (
        mock.patch.object(
            PACKAGE,
            'linux_installer_runtime',
            return_value=(tmp_path / 'installerbase', runtime, None),
        ),
        mock.patch.object(
            PACKAGE, 'macos_installer_template', return_value=tmp_path / 'installerbase'
        ),
        mock.patch.object(PACKAGE, 'run', side_effect=copy_bundles) as builder,
        mock.patch.object(PACKAGE, 'deliver_installer', return_value=archive),
    ):
        PACKAGE.package_app(
            stage,
            tmp_path / 'tools',
            output,
            '2026.11.0',
            maintenance_tool=signed_bundle(tmp_path),
            internal=internal,
        )
    assert_initial_channel(output, channel)
    repositories = ElementTree.parse(output / 'source/config/config.xml').findall(
        'RemoteRepositories/Repository'
    )
    assert tuple(item.findtext('Url') for item in repositories) == PACKAGE.repository_urls(
        channel
    ), 'Offline maintenance retains the selected channel repositories.'
    assert [item.findtext('Enabled') for item in repositories] == ['1'], (
        'Offline maintenance lists the download host alone, enabled.'
    )
    creators = [
        call.args[0]
        for call in builder.call_args_list
        if Path(call.args[0][0]).name == 'binarycreator' + PACKAGE.SUFFIX
    ]
    assert len(creators) == 1, 'Offline packaging builds one installer.'
    assert '--hybrid' in creators[0], 'Offline maintenance permits updates.'
    policy = json.loads((PACKAGE.ROOT / 'data/distribution.json').read_text(encoding='utf-8'))
    held = [
        component
        for component, setting in (
            ('org.easydiffraction.app.claude', 'claude_distribution'),
            ('org.easydiffraction.app.copilot', 'copilot_distribution'),
        )
        if not internal and policy[setting] != 'public'
    ]
    expected = {
        'org.easydiffraction.app.assistant',
        'org.easydiffraction.app.claude',
        'org.easydiffraction.app.copilot',
    } - set(held)
    if not held:
        assert '--exclude' not in creators[0], (
            'The authorised installer carries all three providers.'
        )
    else:
        excluded = creators[0][creators[0].index('--exclude') + 1]
        assert excluded == ','.join(held), (
            'A public installer excludes each provider whose distribution is internal.'
        )
    metadata = json.loads((output / 'installer.json').read_text(encoding='utf-8'))
    assert set(metadata['assistants']) == expected, (
        'The installer identifies every carried provider.'
    )
    packages = output / 'source/packages'
    data = packages / PACKAGE.MAINTENANCE_COMPONENT / 'data'
    if PACKAGE.SYSTEM == 'windows':
        tool = data / 'maintenancetool' / PACKAGE.maintenance_tool_name()
        assert tool.is_file(), 'The installer carries the separately built maintenance tool.'
    elif PACKAGE.SYSTEM == 'macos':
        tool = data / PACKAGE.MAINTENANCE_STAGING / PACKAGE.maintenance_tool_name()
        assert PACKAGE.maintenance_tool_executable(tool).is_file(), (
            'The installer carries the separately built maintenance tool.'
        )
    else:
        # Linux: the tool component carries only the tool's runtime, staged for the swap, and the
        # app component no longer does (ADR-0109).
        # Staged under a name unlike the tool's even on a case-insensitive disk.
        assert sorted(path.relative_to(data).as_posix() for path in data.rglob('*')) == [
            'maintenance-update',
            'maintenance-update/installer-runtime',
            'maintenance-update/installer-runtime/dependencies.json',
            'maintenance-update/installer-runtime/lib',
            'maintenance-update/installer-runtime/lib/library.so',
        ], 'The Linux tool component carries only the staged runtime.'
        app_data = packages / PACKAGE.APP_COMPONENT / 'data'
        assert not (app_data / 'installer-runtime').exists(), (
            'The app component does not carry the tool runtime.'
        )
        manifest = json.loads((app_data / 'payload-manifest.json').read_text())
        assert not any(name.startswith('installer-runtime/') for name in manifest), (
            'The app payload manifest lists no tool runtime file.'
        )
    assert not (output / 'repository').exists(), 'Offline packaging publishes no repository.'


def installer_runtime(folder):
    """A Linux tool runtime as linux_installer_runtime leaves it: one library and its listing."""
    runtime = folder / 'installer-runtime'
    (runtime / 'lib').mkdir(parents=True)
    library = runtime / 'lib/library.so'
    library.write_bytes(b'portable dependency')
    (runtime / 'dependencies.json').write_text(
        json.dumps({library.name: PACKAGE.sha256(library)}) + '\n'
    )
    return runtime


def test_download_archive_keeps_bootstrap_libraries_and_permissions(tmp_path):
    if PACKAGE.SYSTEM != 'linux':
        pytest.skip('Linux bootstrap layout')
    installer = tmp_path / 'EasyDiffraction.run'
    installer.write_bytes(b'installer')
    installer.chmod(0o755)
    runtime = tmp_path / 'installer-runtime'
    (runtime / 'lib').mkdir(parents=True)
    (runtime / 'lib/library.so').write_bytes(b'portable dependency')
    archive = PACKAGE.deliver_installer(installer, runtime)
    unpacked = PACKAGE.unpack_installer(archive, tmp_path / 'download')
    assert unpacked.read_bytes() == b'installer', (
        'Download archive keeps bootstrap libraries and permissions.'
    )
    assert unpacked.stat().st_mode & 0o111 == 0o111, (
        'Download archive keeps bootstrap libraries and permissions.'
    )
    assert (
        unpacked.parent / 'installer-runtime/lib/library.so'
    ).read_bytes() == b'portable dependency', (
        'Download archive keeps bootstrap libraries and permissions.'
    )


def test_installer_runtime_refuses_an_unavailable_dependency(tmp_path):
    result = subprocess.CompletedProcess([], 0, 'libmissing.so.1 => not found\n', '')
    with (
        mock.patch.object(PACKAGE.subprocess, 'run', return_value=result),
        pytest.raises(RuntimeError, match='Unresolved installer dependency'),
    ):
        PACKAGE.collect_linux_installer_libraries(
            tmp_path / 'base', tmp_path, None, 'patchelf', {}
        )


def test_installer_runtime_leaves_the_system_c_library_on_the_host(tmp_path):
    result = subprocess.CompletedProcess([], 0, 'libc.so.6 => /lib/libc.so.6 (0x123)\n', '')
    with mock.patch.object(PACKAGE.subprocess, 'run', return_value=result):
        assert (
            PACKAGE.collect_linux_installer_libraries(
                tmp_path / 'base', tmp_path, None, 'patchelf', {}
            )
            == {}
        ), 'Installer runtime leaves the system c library on the host.'
    assert not list(tmp_path.iterdir()), (
        'Installer runtime leaves the system c library on the host.'
    )


@pytest.mark.parametrize('damage', ['replace', 'add', 'remove', 'link'])
def test_deployment_gate_rejects_runtime_byte_or_membership_changes(tmp_path, damage):
    spec = importlib.util.spec_from_file_location(
        'installer_build', PACKAGE.ROOT / 'tools/installer/build.py'
    )
    build = importlib.util.module_from_spec(spec)
    with mock.patch.dict(sys.modules, {'package': PACKAGE, 'audit': AUDIT}):
        spec.loader.exec_module(build)
    root = tmp_path / 'libexec/edi/codex'
    root.mkdir(parents=True)
    member = root / 'helper'
    member.write_bytes(b'upstream bytes')
    expected = tmp_path / 'expected.json'
    expected.write_text('{"helper": "' + PACKAGE.sha256(member) + '"}')
    build.verify_assistant_payload(tmp_path, expected)
    if damage == 'replace':
        member.write_bytes(b'resigned bytes')
    elif damage == 'add':
        (root / 'unverified-helper').write_bytes(b'extra')
    elif damage == 'remove':
        member.unlink()
    else:
        (root / 'alias').symlink_to('helper')
    with pytest.raises(RuntimeError, match=r'runtime|empty'):
        build.verify_assistant_payload(tmp_path, expected)


@pytest.mark.parametrize('fault', ['none', 'checksum', 'escape'])
@pytest.mark.parametrize('member_kind', ['info', 'pkg'])
def test_pinned_license_acquisition_is_independent_of_the_package_cache(
    tmp_path, fault, member_kind
):
    archive = tmp_path / 'recorded.conda'
    info = io.BytesIO()
    with tarfile.open(fileobj=info, mode='w:zst') as tar:
        member = tarfile.TarInfo(
            'info/licenses/../../escape' if fault == 'escape' else 'info/licenses/LICENSE'
        )
        member.size = len(b'licence text')
        tar.addfile(member, io.BytesIO(b'licence text'))
    with zipfile.ZipFile(archive, 'w') as zipped:
        zipped.writestr(member_kind + '-example.tar.zst', info.getvalue())
        empty = io.BytesIO()
        with tarfile.open(fileobj=empty, mode='w:zst'):
            pass
        zipped.writestr(
            ('pkg' if member_kind == 'info' else 'info') + '-example.tar.zst', empty.getvalue()
        )
    metadata = {
        'name': 'example',
        'url': 'https://conda.anaconda.org/conda-forge/linux-64/example.conda',
        'sha256': '0' * 64 if fault == 'checksum' else PACKAGE.sha256(archive),
    }
    target = tmp_path / 'licenses'
    with mock.patch.object(
        PACKAGE.urllib.request, 'urlopen', side_effect=lambda *_args, **_kwargs: archive.open('rb')
    ):
        if fault == 'none':
            PACKAGE.acquire_package_licenses(metadata, tmp_path, target)
            assert (target / 'LICENSE').read_bytes() == b'licence text', (
                'Pinned license acquisition is independent of the package cache.'
            )
        else:
            with pytest.raises(RuntimeError, match=r'checksum|unsafe'):
                PACKAGE.acquire_package_licenses(metadata, tmp_path, target)
    assert not (tmp_path / 'escape').exists(), (
        'Pinned license acquisition is independent of the package cache.'
    )


@pytest.mark.parametrize('recovered', [False, True])
def test_packaging_uses_acquired_licenses_when_the_original_cache_is_absent(tmp_path, recovered):
    prefix = tmp_path / 'prefix'
    (prefix / 'conda-meta').mkdir(parents=True)
    source = prefix / 'lib/portable.so'
    source.parent.mkdir()
    source.write_bytes(b'portable library')
    (prefix / 'conda-meta/portable.json').write_text(
        '{"name":"portable","files":["lib/portable.so"],"link":{"source":"missing-cache"}}'
    )
    acquired, notices = tmp_path / 'acquired', tmp_path / 'notices'
    notices.mkdir()
    if recovered:
        (acquired / 'portable').mkdir(parents=True)
        (acquired / 'portable/LICENSE').write_text('portable licence')
        PACKAGE.installer_runtime_notices({'portable.so': str(source)}, prefix, notices, acquired)
        assert (notices / 'portable/LICENSE').read_text(encoding='utf-8') == 'portable licence', (
            'Packaging uses acquired licenses when the original cache is absent.'
        )
    else:
        with pytest.raises(RuntimeError, match='No dependency licence'):
            PACKAGE.installer_runtime_notices(
                {'portable.so': str(source)}, prefix, notices, acquired
            )


# Voice input links Qt Multimedia itself (ADR-0107); its QML part is still refused.
@pytest.mark.parametrize(
    'name',
    [
        'libQt6WebEngineCore.so.6',
        'Qt6MultimediaQuick.dll',
        'QtWebEngineCore',
        'libQt6Widgets.so.6',
        'Qt6Widgets.dll',
        'QtWidgets',
    ],
)
def test_bundle_audit_rejects_unrelated_native_qt_components(tmp_path, name):
    (tmp_path / name).write_bytes(b'\x7fELFunneeded module')
    with pytest.raises(RuntimeError, match='Unused Qt component'):
        AUDIT.audit_bundle(tmp_path)


# Qt Multimedia's FFmpeg plugin and FFmpeg's libraries are left out of every bundle (ADR-0107).
@pytest.mark.parametrize(
    ('name', 'magic'),
    [
        (
            'EasyDiffraction.app/Contents/PlugIns/multimedia/libffmpegmediaplugin.dylib',
            b'\xcf\xfa\xed\xfe',
        ),
        ('plugins/multimedia/ffmpegmediaplugin.dll', b'MZ'),
        ('lib/libavcodec.so.61', b'\x7fELF'),
        ('bin/avformat-61.dll', b'MZ'),
    ],
)
def test_bundle_audit_rejects_deployed_ffmpeg(tmp_path, name, magic):
    (tmp_path / name).parent.mkdir(parents=True)
    (tmp_path / name).write_bytes(magic + b'media library')
    with pytest.raises(RuntimeError, match=f'^FFmpeg was deployed: {re.escape(name)}$'):
        AUDIT.audit_bundle(tmp_path)


def test_bundle_audit_counts_one_library_and_lists_its_module(tmp_path):
    library = tmp_path / 'libQt6Gui.so.6'
    library.write_bytes(b'\x7fELFgui library')
    (tmp_path / 'alias').symlink_to(library.name)
    result = AUDIT.audit_bundle(tmp_path)
    assert result['regular_file_bytes'] == library.stat().st_size, (
        'Bundle audit counts one library and lists its module.'
    )
    assert result['qt_modules'] == [library.name], (
        'Bundle audit counts one library and lists its module.'
    )


def test_windows_clean_environment_accepts_uppercase_systemroot(tmp_path):
    with (
        mock.patch.object(PACKAGE, 'SYSTEM', 'windows'),
        mock.patch.dict(os.environ, {'SYSTEMROOT': str(tmp_path)}, clear=True),
    ):
        env = PACKAGE.clean_environment(tmp_path / 'home')
    assert env['PATH'] == str(tmp_path / 'System32') + os.pathsep + str(tmp_path), (
        'Windows clean environment accepts uppercase SystemRoot.'
    )


@pytest.mark.parametrize('name', ['libgcc', 'libstdcxx', 'libgomp', 'libfreetype6'])
def test_split_runtime_packages_retain_the_exact_upstream_licenses(tmp_path, name):
    policy = PACKAGE.json.loads(
        (PACKAGE.ROOT / 'tools/installer/licenses/manifest.json').read_text(encoding='utf-8')
    )
    package = policy['packages'][name]
    metadata = {'name': name, 'version': package['version'], 'license': package['license']}
    assert PACKAGE.bundled_runtime_licenses(metadata, tmp_path / 'notices'), (
        'Split runtime packages retain the exact upstream licenses.'
    )
    for filename in package['files']:
        assert (
            PACKAGE.sha256(tmp_path / 'notices' / filename) == policy['files'][filename]['sha256']
        ), 'Split runtime packages retain the exact upstream licenses.'
    metadata['version'] = '999.0.0'
    assert not PACKAGE.bundled_runtime_licenses(metadata, tmp_path / 'wrong-version'), (
        'Split runtime packages retain the exact upstream licenses.'
    )
    assert not (tmp_path / 'wrong-version').exists(), (
        'Split runtime packages retain the exact upstream licenses.'
    )


def test_installation_lifecycles_have_distinct_real_temp_directories(tmp_path):
    offline = PACKAGE.clean_environment(tmp_path / 'offline')
    online = PACKAGE.clean_environment(tmp_path / 'online')
    assert offline['TEMP'] != online['TEMP'], (
        'Installation lifecycles have distinct real temp directories.'
    )
    for env in [offline, online]:
        assert env['TEMP'] == env['TMP'] == env['TMPDIR'], (
            'Installation lifecycles have distinct real temp directories.'
        )
        assert Path(env['TEMP']).is_dir(), (
            'Installation lifecycles have distinct real temp directories.'
        )


@pytest.mark.parametrize('damage', ['none', 'source', 'history', 'version', 'reused'])
def test_prepared_release_inputs_share_one_identity(tmp_path, damage):
    release = {
        'version': '2026.11.0',
        'commit': 'a' * 40,
        'date': '2026-11-05',
        'notes': {
            'Added': [],
            'Fixed': [{'title': 'Improve fitting', 'pull_request': 1}],
            'Changed': [],
        },
    }
    plan = {
        'version': release['version'],
        'commit': release['commit'],
        'reused': damage == 'reused',
    }
    if damage == 'version':
        plan['version'] = '2026.11.1'
    history = {
        'schema': 'edi.releases/1',
        'baseline_commit': 'b' * 40,
        'releases': [] if damage == 'history' else [release],
    }
    for name, value in [
        ('plan.json', plan),
        ('release.json', release),
        ('release-history.json', history),
    ]:
        (tmp_path / name).write_text(PACKAGE.json.dumps(value))
    if damage == 'none':
        assert PACKAGE.read_release_plan(tmp_path, 'a' * 40) == release, (
            'Prepared release inputs share one identity.'
        )
    else:
        with pytest.raises(RuntimeError, match=r'match|uniquely|disagree|already exists'):
            PACKAGE.read_release_plan(tmp_path, 'c' * 40 if damage == 'source' else 'a' * 40)


def test_deployed_licenses_follow_runtime_paths_instead_of_compiler_copies():
    spec = importlib.util.spec_from_file_location(
        'installer_build', PACKAGE.ROOT / 'tools/installer/build.py'
    )
    build = importlib.util.module_from_spec(spec)
    with mock.patch.dict(sys.modules, {'package': PACKAGE, 'audit': AUDIT}):
        spec.loader.exec_module(build)
    records = [
        {'name': 'runtime', 'files': ['lib/libgcc_s.so.1']},
        {'name': 'compiler', 'files': ['lib/gcc/target/14/libgcc_s.so.1']},
        {'name': 'windows', 'files': ['Library/bin/Qt6Core.dll']},
    ]
    assert build.deployed_package_names(
        [Path('lib/libgcc_s.so.1'), Path('bin/Qt6Core.dll')], records
    ) == {'runtime', 'windows'}, (
        'Deployed licenses follow runtime paths instead of compiler copies.'
    )
    records.append({'name': 'conflict', 'files': ['lib/libgcc_s.so.1']})
    with pytest.raises(RuntimeError, match='Ambiguous'):
        build.deployed_package_names([Path('lib/libgcc_s.so.1')], records)


@pytest.mark.parametrize('damage', ['none', 'package', 'empty', 'missing', 'escape'])
def test_windows_runtime_uses_locked_dlls_and_refuses_invalid_inventory(tmp_path, damage):
    spec = importlib.util.spec_from_file_location(
        'installer_build', PACKAGE.ROOT / 'tools/installer/build.py'
    )
    build = importlib.util.module_from_spec(spec)
    with mock.patch.dict(sys.modules, {'package': PACKAGE, 'audit': AUDIT}):
        spec.loader.exec_module(build)
    prefix = tmp_path / 'prefix'
    metadata = prefix / 'conda-meta'
    metadata.mkdir(parents=True)
    stage = tmp_path / 'stage'
    (stage / 'bin').mkdir(parents=True)
    assistant = stage / 'libexec/edi/codex/helper.dll'
    assistant.parent.mkdir(parents=True)
    assistant.write_bytes(b'official helper')
    for package, dll in [('vc14_runtime', 'msvcp140.dll'), ('vcomp14', 'vcomp140.dll')]:
        member = 'Library/bin/' + dll
        source = prefix / member
        source.parent.mkdir(parents=True, exist_ok=True)
        source.write_bytes(package.encode())
        (stage / 'bin' / dll).write_bytes(b'older runtime')
        inventory = [member, 'Library/include/header.h']
        if package == 'vcomp14':
            if damage == 'package':
                continue
            if damage == 'empty':
                inventory = []
            elif damage == 'missing':
                source.unlink()
            elif damage == 'escape':
                inventory = ['../escape.dll']
        (metadata / (package + '.json')).write_text(
            json.dumps({'name': package, 'files': inventory}), encoding='utf-8'
        )
    if damage == 'none':
        build.copy_windows_compiler_runtime(prefix, stage)
        assert (stage / 'bin/msvcp140.dll').read_bytes() == b'vc14_runtime', (
            'Windows runtime uses locked DLLs and refuses invalid inventory.'
        )
        assert (stage / 'bin/vcomp140.dll').read_bytes() == b'vcomp14', (
            'Windows runtime uses locked DLLs and refuses invalid inventory.'
        )
        assert sorted(path.name for path in (stage / 'bin').iterdir()) == [
            'msvcp140.dll',
            'vcomp140.dll',
        ], 'Windows runtime uses locked DLLs and refuses invalid inventory.'
    else:
        with pytest.raises(RuntimeError, match='runtime'):
            build.copy_windows_compiler_runtime(prefix, stage)
    assert assistant.read_bytes() == b'official helper', (
        'Windows runtime uses locked DLLs and refuses invalid inventory.'
    )


@pytest.mark.parametrize('different', [False, True])
def test_windows_runtime_only_coalesces_identical_copies(tmp_path, different):
    stage = tmp_path / 'stage with spaces'
    stage.mkdir()
    shipped = stage / 'msvcp140.dll'
    shipped.write_bytes(b'locked runtime')
    original = tmp_path / 'msvcp140.dll'
    original.write_bytes(b'other runtime' if different else shipped.read_bytes())
    script = tmp_path / 'check.cmake'
    resolver = PACKAGE.ROOT / 'tools/installer/windows-runtime.cmake'
    script.write_text(
        f'include("{resolver.as_posix()}")\n'
        f'set(STAGE "{stage.as_posix()}")\n'
        f'edi_choose_runtime_copy(msvcp140.dll selected "{original.as_posix()}" '
        f'"{shipped.as_posix()}")\n'
        f'if(NOT selected STREQUAL "{shipped.as_posix()}")\n'
        '    message(FATAL_ERROR "Expected the staged path")\n'
        'endif()\n',
        encoding='utf-8',
    )
    result = subprocess.run(['cmake', '-P', script], capture_output=True, text=True, check=False)
    assert (result.returncode != 0) is different, (
        'Windows runtime only coalesces identical copies.',
        result.stderr,
    )
    if different:
        assert 'Different Windows runtime copies found' in result.stderr, (
            'Windows runtime only coalesces identical copies.'
        )


def test_signed_packaging_refuses_a_missing_maintenance_tool(tmp_path, monkeypatch):
    monkeypatch.setattr(PACKAGE, 'SYSTEM', 'macos')
    monkeypatch.setenv('EDI_CODESIGN', '1')
    with (
        mock.patch.object(PACKAGE, 'build_maintenance_tool') as build,
        pytest.raises(RuntimeError, match='separately signed maintenance tool'),
    ):
        PACKAGE.add_maintenance_tool(tmp_path / 'packages', None, tmp_path, tmp_path, '1.0')
    build.assert_not_called()


def signed_bundle(tmp_path):
    bundle = tmp_path / PACKAGE.maintenance_tool_name()
    executable = PACKAGE.maintenance_tool_executable(bundle)
    executable.parent.mkdir(parents=True, exist_ok=True)
    executable.write_bytes(b'signed tool')
    return bundle


@pytest.mark.parametrize(
    ('authority', 'accepted'),
    [
        ('Developer ID Application: European Spallation Source Eric (W2AG9MPZ43)', True),
        ('Developer ID Application: Someone Else (AAAAAAAAAA)', False),
        ('Apple Development: European Spallation Source Eric (W2AG9MPZ43)', False),
        (None, False),
    ],
)
def test_signed_maintenance_tool_needs_the_developer_id(
    tmp_path, monkeypatch, authority, accepted
):
    monkeypatch.setattr(PACKAGE, 'SYSTEM', 'macos')  # the macOS check, on every runner
    monkeypatch.setenv('EDI_CODESIGN', '1')
    monkeypatch.setenv(
        'EDI_CODESIGN_MAC_IDENTITY',
        'Developer ID Application: European Spallation Source Eric (W2AG9MPZ43)',
    )
    display = '' if authority is None else f'Authority={authority}\nAuthority=Apple Root CA\n'
    result = subprocess.CompletedProcess([], 0, stdout='', stderr=display)
    with (
        mock.patch.object(PACKAGE, 'run') as verify,
        mock.patch.object(PACKAGE.subprocess, 'run', return_value=result),
    ):
        if accepted:
            PACKAGE.check_maintenance_tool(signed_bundle(tmp_path))
        else:
            with pytest.raises(RuntimeError, match='Maintenance tool is'):
                PACKAGE.check_maintenance_tool(signed_bundle(tmp_path))
    assert '--strict' in verify.call_args_list[0].args[0]


def test_unsigned_build_checks_only_the_ad_hoc_signature(tmp_path, monkeypatch):
    monkeypatch.setattr(PACKAGE, 'SYSTEM', 'macos')  # the macOS check, on every runner
    monkeypatch.delenv('EDI_CODESIGN', raising=False)
    with (
        mock.patch.object(PACKAGE, 'run') as verify,
        mock.patch.object(PACKAGE.subprocess, 'run') as display,
    ):
        PACKAGE.check_maintenance_tool(signed_bundle(tmp_path))
    verify.assert_called_once()
    display.assert_not_called()


@pytest.mark.parametrize('signed', [False, True])
def test_windows_maintenance_tool_is_verified_only_when_signed(tmp_path, monkeypatch, signed):
    monkeypatch.setattr(PACKAGE, 'SYSTEM', 'windows')
    if signed:
        monkeypatch.setenv('EDI_CODESIGN', '1')
    else:
        monkeypatch.delenv('EDI_CODESIGN', raising=False)
    with mock.patch.object(PACKAGE, 'verify_windows_signature') as verify:
        PACKAGE.check_maintenance_tool(signed_bundle(tmp_path))
    assert verify.call_count == (1 if signed else 0)


@pytest.mark.parametrize('damage', ['written', 'left'])
def test_installed_maintenance_tool_must_be_the_shipped_one(tmp_path, monkeypatch, damage):
    monkeypatch.setattr(PACKAGE, 'SYSTEM', 'macos')
    monkeypatch.delenv('EDI_CODESIGN', raising=False)
    bundle = signed_bundle(tmp_path)
    expected = PACKAGE.sha256(PACKAGE.maintenance_tool_executable(bundle))
    if damage == 'written':
        PACKAGE.maintenance_tool_executable(bundle).write_bytes(b'written by the installer')
    else:
        (tmp_path / 'maintenance-update').mkdir()
    with mock.patch.object(PACKAGE, 'run'), pytest.raises(RuntimeError, match='maintenance tool'):
        PACKAGE.verify_installed_maintenance_tool(tmp_path, {'maintenance_tool_sha256': expected})


def test_installed_maintenance_tool_check_passes_for_the_shipped_tool(tmp_path, monkeypatch):
    monkeypatch.setattr(PACKAGE, 'SYSTEM', 'macos')
    monkeypatch.delenv('EDI_CODESIGN', raising=False)
    bundle = signed_bundle(tmp_path)
    expected = PACKAGE.sha256(PACKAGE.maintenance_tool_executable(bundle))
    with mock.patch.object(PACKAGE, 'run') as verify:
        PACKAGE.verify_installed_maintenance_tool(tmp_path, {'maintenance_tool_sha256': expected})
    assert verify.call_args.args[0][:3] == ['codesign', '--verify', '--strict']


@pytest.mark.parametrize('damage', [None, 'library', 'listing', 'staged', 'backup'])
def test_installed_linux_tool_needs_its_whole_runtime(tmp_path, monkeypatch, damage):
    # Linux has no signed tool: the check is the runtime the tool loads, swapped in (ADR-0109).
    monkeypatch.setattr(PACKAGE, 'SYSTEM', 'linux')
    (tmp_path / 'MaintenanceTool').write_bytes(b'tool')
    runtime = installer_runtime(tmp_path)
    if damage == 'library':
        (runtime / 'lib/library.so').write_bytes(b'changed')
    elif damage == 'listing':
        (runtime / 'dependencies.json').unlink()
    elif damage == 'staged':
        (tmp_path / 'maintenance-update').mkdir()
    elif damage == 'backup':
        (tmp_path / 'installer-runtime.old').mkdir()
    if damage is None:
        PACKAGE.verify_installed_maintenance_tool(tmp_path, {})
    else:
        with pytest.raises(RuntimeError, match='maintenance tool'):
            PACKAGE.verify_installed_maintenance_tool(tmp_path, {})


# The installed app's smoke run: two minutes, one more try after a timeout, never after a failure.
@pytest.mark.parametrize(
    ('outcomes', 'calls', 'raised'),
    [
        (['timeout', 'ok'], 2, None),
        (['timeout', 'timeout'], 2, subprocess.TimeoutExpired),
        (['failed'], 1, subprocess.CalledProcessError),
        (['ok'], 1, None),
    ],
)
def test_smoke_run_retries_once_after_a_timeout(tmp_path, outcomes, calls, raised):
    seen = []

    def fake_run(args, **kwargs):
        seen.append(kwargs['timeout'])
        outcome = outcomes[len(seen) - 1]
        if outcome == 'timeout':
            raise subprocess.TimeoutExpired(args, kwargs['timeout'])
        if outcome == 'failed':
            raise subprocess.CalledProcessError(1, args)

    with mock.patch.object(PACKAGE, 'run', fake_run):
        if raised is None:
            PACKAGE.smoke_installed_app(tmp_path / 'app', tmp_path, {}, tmp_path)
        else:
            with pytest.raises(raised):
                PACKAGE.smoke_installed_app(tmp_path / 'app', tmp_path, {}, tmp_path)
    assert seen == [120] * calls
    assert (tmp_path / 'app.log').read_text().count('--- smoke run') == calls


def test_voice_component_inputs_are_the_model_pin_and_whisper_release():
    pins = json.loads((PACKAGE.ROOT / 'tools/deps/voice/models.json').read_text(encoding='utf-8'))
    cmake = (PACKAGE.ROOT / 'cmake/EdiWhisper.cmake').read_text(encoding='utf-8')
    whisper = re.search(r'^set\(EDI_WHISPER_VERSION (\S+)\)$', cmake, re.MULTILINE).group(1)
    expected = {
        'model_sha256': pins['models']['small']['sha256'],
        'vad_sha256': pins['models']['vad']['sha256'],
        'whisper_cpp': whisper,
    }
    build, files = PACKAGE.COMPONENT_INPUTS[PACKAGE.VOICE_COMPONENT]
    assert {k: v for k, v in build.items() if k != 'build'} == expected, (
        'The voice component is decided by its model and detector checksums and whisper.cpp '
        'release only'
    )
    assert isinstance(build['build'], int), 'The voice build carries a number to raise by hand'
    assert files == (), 'No whole file decides the voice component'


def test_voice_stage_needs_the_pinned_detector_and_its_manifest_entry(tmp_path):
    model, vad = tmp_path / 'model.bin', tmp_path / 'vad.bin'
    model.write_bytes(b'speech model')
    vad.write_bytes(b'speech detector')
    pin = {'file': model.name, 'bytes': model.stat().st_size, 'sha256': PACKAGE.sha256(model)}
    vad_pin = {'file': vad.name, 'bytes': vad.stat().st_size, 'sha256': PACKAGE.sha256(vad)}
    PACKAGE.check_voice_model(tmp_path, pin, vad_pin)
    PACKAGE.write_voice_manifest(tmp_path, pin, vad_pin)
    manifest = json.loads((tmp_path / 'voice-model.json').read_text(encoding='utf-8'))
    assert manifest == {'schema': 'edi.voice-model/1', **pin, 'vad': vad_pin}, (
        'The manifest keeps the model fields and adds the detector'
    )
    for changed in [{'bytes': vad_pin['bytes'] + 1}, {'sha256': '0' * 64}]:
        with pytest.raises(RuntimeError, match='differs from its pinned size or SHA-256'):
            PACKAGE.check_voice_model(tmp_path, pin, {**vad_pin, **changed})
    vad.unlink()
    with pytest.raises(RuntimeError, match=r'no voice model vad\.bin'):
        PACKAGE.check_voice_model(tmp_path, pin, vad_pin)


@pytest.mark.parametrize('withheld', [False, True], ids=['carried', 'testing-online'])
def test_voice_is_its_own_component_unless_the_testing_repository_withholds_it(tmp_path, withheld):
    # Every offline installer and a stable online repository carry it (edi ADR-0071, ADR-0111); a
    # testing online repository has no route for its archive, so it leaves it out entirely.
    data, packages = tmp_path / 'data', tmp_path / 'packages'
    folder = data / PACKAGE.VOICE_MODEL
    folder.mkdir(parents=True)
    pins = []
    for name in ['model.bin', 'vad.bin']:
        (folder / name).write_bytes(name.encode())
        pins.append({
            'file': name,
            'bytes': (folder / name).stat().st_size,
            'sha256': PACKAGE.sha256(folder / name),
        })
    (data / 'bin').mkdir()
    with (
        mock.patch.object(PACKAGE, 'release_voice_pin', return_value=pins[0]),
        mock.patch.object(PACKAGE, 'release_vad_pin', return_value=pins[1]),
    ):
        PACKAGE.place_voice(data, packages, '26.18', withheld=withheld)
    assert not (data / 'share').exists(), 'The model never stays in the app payload'
    voice = packages / PACKAGE.VOICE_COMPONENT
    if withheld:
        assert not voice.exists(), 'A testing online repository lists no voice component'
    else:
        assert (voice / 'data' / PACKAGE.VOICE_MODEL / 'model.bin').is_file(), (
            'The installer carries the model in its voice component'
        )
        assert (voice / 'meta/package.xml').is_file()


@pytest.mark.parametrize(
    ('internal', 'testing_online', 'withheld'),
    [
        (False, False, []),
        (True, True, []),
        (False, True, ['org.easydiffraction.app.claude', 'org.easydiffraction.app.copilot']),
    ],
    ids=['public', 'internal-testing-online', 'public-testing-online'],
)
def test_testing_online_repository_withholds_claude_and_copilot(
    tmp_path, internal, testing_online, withheld
):
    # Both are public since 26.18, but their archives are over what a testing repository on the
    # download site holds, so only a public testing online repository leaves them out
    # (edi ADR-0108).
    for name in PACKAGE.ASSISTANT_COMPONENTS:
        (tmp_path / name).mkdir()
    assert (
        PACKAGE.withheld_components(tmp_path, internal=internal, testing_online=testing_online)
        == withheld
    )


def test_voice_row_sorts_after_the_assistant(tmp_path):
    PACKAGE.write_voice_metadata(tmp_path, '26.18')
    voice = ElementTree.parse(tmp_path / 'package.xml')
    assert int(voice.findtext('SortingPriority')) < 100, (
        'Voice input sorts below the AI assistant (100)'
    )
    assert voice.findtext('DisplayName') == 'Voice input for AI assistants', (
        'The row names voice input'
    )
