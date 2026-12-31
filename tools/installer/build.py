# SPDX-License-Identifier: BSD-3-Clause
"""Deploy the native application using its qualified Crysta SDK."""

import argparse
import datetime
import json
import os
import platform
import plistlib
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from audit import audit_bundle
from package import (
    PLATFORM_ID,
    ROOT,
    SYSTEM,
    collect_dependency_licenses,
    deployed_package_names,
    macos_signing,
    notarise_signed_macos_app,
    payload_manifest,
    read_release_plan,
    relocate_linux,
    run,
    sha256,
    sign_windows,
    signtool,
    stage_voice_model,
    windows_signing,
)
from plan import (  # tools/release, which package puts on the path
    NEXT_NOTES,
    is_version,
    preview_notes,
    version_key,
)

__all__ = ('deployed_package_names',)

WINDOWS_CXX_FLAGS = '/utf-8 /EHsc /Zc:ternary'


def collect_notices(stage: Path, qt: Path, crysta: Path, inputs: Path) -> None:
    """Retain licences for the deployed runtime rather than the entire build toolchain."""
    notices = stage / (
        'EasyDiffraction.app/Contents/Resources/licenses/dependencies'
        if SYSTEM == 'macos'
        else 'share/doc/edi/dependencies'
    )
    notices.mkdir(parents=True, exist_ok=True)
    shutil.copy2(crysta / 'LICENSE', notices / 'crysta-LICENSE')
    records = (qt.parent if SYSTEM == 'windows' else qt) / 'conda-meta'
    if not records.is_dir():
        raise RuntimeError(
            'Packaging requires the locked dependency records for its licence inventory'
        )
    deployed_files = []
    for path in stage.rglob('*'):
        if path.is_file() and not path.is_symlink():
            with path.open('rb') as stream:
                if stream.read(4)[:2] not in {
                    b'\x7fE',
                    b'MZ',
                    b'\xfe\xed',
                    b'\xce\xfa',
                    b'\xcf\xfa',
                    b'\xca\xfe',
                    b'\xbe\xba',
                    b'\xbf\xba',
                }:
                    continue
            deployed_files.append(path.relative_to(stage))
    collect_dependency_licenses(deployed_files, records, notices, inputs)


def copy_windows_compiler_runtime(prefix: Path, stage: Path) -> None:
    """Stage the locked C++ and OpenMP runtime before Windows resolves system DLLs."""
    prefix = prefix.resolve()
    remaining = {'vc14_runtime', 'vcomp14'}
    for path in (prefix / 'conda-meta').glob('*.json'):
        record = json.loads(path.read_text(encoding='utf-8'))
        if record['name'] not in remaining:
            continue
        libraries = [name for name in record.get('files', []) if name.lower().endswith('.dll')]
        if not libraries:
            raise RuntimeError('Locked Windows runtime contains no DLLs')
        for name in libraries:
            relative = Path(name)
            source = prefix / relative
            if (
                relative.is_absolute()
                or '..' in relative.parts
                or not source.resolve().is_relative_to(prefix)
            ):
                raise RuntimeError('Windows runtime inventory escapes its package prefix')
            if not source.is_file():
                raise RuntimeError('Locked Windows runtime DLL is missing')
            shutil.copy2(source, stage / 'bin' / relative.name)
        remaining.remove(record['name'])
    if remaining:
        raise RuntimeError('Locked Windows compiler runtime packages are missing')


def strip_linux_cpp_debug(stage: Path, strip: Path) -> None:
    """Remove debug sections from the staged C++ runtime while retaining its ELF ABI."""
    library_dir = (stage / 'lib').resolve()
    runtime = (library_dir / 'libstdc++.so.6').resolve(strict=True)
    if runtime.parent != library_dir or not runtime.is_file():
        raise RuntimeError('The staged C++ runtime resolves outside the library directory')
    with runtime.open('rb') as stream:
        if stream.read(4) != b'\x7fELF':
            raise RuntimeError('The staged C++ runtime is not ELF')
    with tempfile.TemporaryDirectory(dir=library_dir) as directory:
        candidate = Path(directory) / runtime.name
        shutil.copy2(runtime, candidate)
        run([strip, '--strip-debug', candidate])
        if candidate.stat().st_size < runtime.stat().st_size:
            candidate.replace(runtime)


MACOS_SYSTEM_PATHS = ('/usr/lib/', '/System/')
MACHO_MAGICS = {b'\xca\xfe\xba\xbe', b'\xcf\xfa\xed\xfe'}
MH_EXECUTE = 2


def macho_commands(path: Path) -> list[tuple[int, list[str], list[str]]]:
    """Each 64-bit slice of a Mach-O as (file type, load paths, rpaths); [] for other files."""
    data = path.read_bytes()
    if data[:4] == b'\xca\xfe\xba\xbe':
        count = struct.unpack('>I', data[4:8])[0]
        offsets = [struct.unpack('>I', data[16 + 20 * i : 20 + 20 * i])[0] for i in range(count)]
    elif data[:4] == b'\xcf\xfa\xed\xfe':
        offsets = [0]
    else:
        return []
    slices = []
    for base in offsets:
        if data[base : base + 4] != b'\xcf\xfa\xed\xfe':
            continue
        filetype, ncmds = struct.unpack('<II', data[base + 12 : base + 20])
        loads, rpaths, at = [], [], base + 32
        for _ in range(ncmds):
            cmd, size = struct.unpack('<II', data[at : at + 8])
            # LC_LOAD_DYLIB, LC_LOAD_WEAK_DYLIB, LC_REEXPORT_DYLIB, LC_RPATH
            if cmd in {0xC, 0x80000018, 0x8000001F, 0x8000001C}:
                offset = struct.unpack('<I', data[at + 8 : at + 12])[0]
                name = data[at + offset : at + size].split(b'\0')[0].decode()
                (rpaths if cmd == 0x8000001C else loads).append(name)
            at += size
        slices.append((filetype, loads, rpaths))
    return slices


def macho_files(bundle: Path) -> list[Path]:
    """Every Mach-O file in the bundle, links excluded."""
    found = []
    for path in sorted(bundle.rglob('*')):
        if path.is_symlink() or not path.is_file():
            continue
        with path.open('rb') as stream:
            if stream.read(4) in MACHO_MAGICS:
                found.append(path)
    return found


def outside_bundle(name: str) -> bool:
    """An absolute path that is not part of macOS itself."""
    return name.startswith('/') and not name.startswith(MACOS_SYSTEM_PATHS)


def drop_macos_build_rpaths(bundle: Path) -> None:
    """Remove the build machine's library folders that the toolchain adds as rpaths."""
    for path in macho_files(bundle):
        rpaths = {rpath for _, _, found in macho_commands(path) for rpath in found}
        for rpath in sorted(rpaths):
            if outside_bundle(rpath):
                run(['install_name_tool', '-delete_rpath', rpath, path])


def expand_macos_path(name: str, loader: Path, executable: Path) -> Path | None:
    """A load path or rpath with @loader_path and @executable_path filled in; None for @rpath."""
    for token, folder in (('@loader_path', loader), ('@executable_path', executable)):
        if name.startswith(token):
            return Path(str(folder) + name[len(token) :])
    return Path(name) if name.startswith('/') else None


def check_macos_load_paths(bundle: Path) -> None:
    """Refuse a Mach-O naming a path outside the bundle or a library the bundle does not have.

    An absolute load path or rpath must be part of macOS. An @rpath, @loader_path or
    @executable_path library must be a file in the bundle: an executable finds it through its own
    rpaths (a helper is its own process), a library through its own and the application's.
    """
    macos = bundle / 'Contents/MacOS'
    main = macos / bundle.stem
    main_rpaths = []
    if main.is_file():
        main_rpaths = [rpath for _, _, found in macho_commands(main) for rpath in found]
    inside = bundle.resolve()
    problems = []
    for path in macho_files(bundle):
        shown = path.relative_to(bundle).as_posix()
        for filetype, loads, rpaths in macho_commands(path):
            problems += [f'{shown}: rpath {rpath}' for rpath in rpaths if outside_bundle(rpath)]
            executable = path.parent if filetype == MH_EXECUTE else macos
            searched = rpaths if filetype == MH_EXECUTE else rpaths + main_rpaths
            for name in loads:
                if name.startswith('/'):
                    if outside_bundle(name):
                        problems.append(f'{shown}: loads {name}')
                    continue
                if name.startswith('@rpath/'):
                    folders = [expand_macos_path(r, path.parent, executable) for r in searched]
                    tail = name[len('@rpath/') :]
                    candidates = [folder / tail for folder in folders if folder is not None]
                else:
                    candidates = [expand_macos_path(name, path.parent, executable)]
                if not any(
                    c is not None and c.resolve().is_file() and c.resolve().is_relative_to(inside)
                    for c in candidates
                ):
                    problems.append(f'{shown}: {name} is not in the bundle')
    if problems:
        raise RuntimeError(
            'macOS bundle names libraries outside itself:\n  ' + '\n  '.join(problems)
        )


# The signature's permission to use the microphone (ADR-0107). The text macOS shows when the app
# first asks for it comes from the app's own Info.plist (app/resources/macos/Info.plist.in).
APP_ENTITLEMENTS = {'com.apple.security.device.audio-input': True}


APP_INFO_PLIST = ROOT / 'app/resources/macos/Info.plist.in'


def check_microphone_use() -> None:
    """Require the microphone's usage text in the app's Info.plist template.

    macOS refuses the microphone without it. CMake makes the bundle's Info.plist from this file,
    and Qt links its microphone permission plugin only when the text is there; the installed app's
    smoke receipt reports that plugin.
    """
    with APP_INFO_PLIST.open('rb') as handle:
        text = plistlib.load(handle).get('NSMicrophoneUsageDescription')
    if not isinstance(text, str) or not text.strip():
        raise RuntimeError(
            f'{APP_INFO_PLIST.relative_to(ROOT)} has no NSMicrophoneUsageDescription; '
            'macOS would refuse voice input'
        )


# Qt Multimedia's media plugins play and record media files through FFmpeg and its codecs. The app
# only records from the microphone, which Qt Multimedia does without a plugin (ADR-0107). Linux and
# Windows never deploy them (EXCLUDE_PLUGIN_TYPES in app/CMakeLists.txt); macdeployqt cannot skip a
# plugin type, so on macOS the plugins and the libraries only they load are removed here. So is the
# macOS style plugin: it only draws Qt Widgets, which nothing else in the app loads.
def drop_media_plugins(bundle: Path) -> list[str]:
    """Remove media and widget style plugins and the libraries only they load; return what went."""
    unused = [
        folder.resolve()
        for folder in (bundle / 'Contents/PlugIns/multimedia', bundle / 'Contents/PlugIns/styles')
        if folder.is_dir()
    ]
    if not unused:
        return []
    native = {
        path.resolve()
        for path in bundle.rglob('*')
        if path.is_file() and not path.is_symlink() and path.read_bytes()[:4] in MACHO_MAGIC
    }
    by_name = {}
    for path in bundle.rglob('*'):
        if path.exists() and path.resolve() in native:
            by_name.setdefault(path.name, set()).add(path.resolve())
    loads = {
        path: {
            library
            for _, names, _ in macho_commands(path)
            for name in names
            for library in by_name.get(Path(name).name, ())
        }
        for path in native
    }

    def reached(roots: set) -> set:
        found, todo = set(roots), list(roots)
        while todo:
            for library in loads.get(todo.pop(), ()):
                if library not in found:
                    found.add(library)
                    todo.append(library)
        return found

    from_plugins = reached({
        path for path in native if any(path.is_relative_to(folder) for folder in unused)
    })
    dropped = from_plugins - reached(native - from_plugins)
    for path in sorted(dropped):
        if path.exists():
            path.unlink()
    for folder in unused:
        shutil.rmtree(folder)
    for path in sorted(bundle.rglob('*')):
        if path.is_symlink() and not path.exists():
            path.unlink()
    return sorted(path.relative_to(bundle.resolve()).as_posix() for path in dropped)


def macos_signing_args() -> list[str]:
    """Sign ad hoc or use the Developer ID, hardening bundles that need notarisation."""
    if os.environ.get('EDI_CODESIGN') != '1':
        return ['--sign', '-']
    identity = os.environ.get('EDI_CODESIGN_MAC_IDENTITY', '')
    if not identity:
        raise RuntimeError('Signing is on but the macOS signing identity is not set')
    runtime = ['--options', 'runtime'] if os.environ.get('EDI_NOTARISE_APP') == '1' else []
    return [*runtime, '--timestamp', '--sign', identity]


def sign_macos_app(bundle: Path) -> None:
    """Sign the application bundle, with its entitlements. The upstream runtime is outside it."""
    signing = macos_signing_args()
    signatures = MACHO_MAGIC
    paths = sorted(bundle.rglob('*'), key=lambda path: len(path.parts), reverse=True)
    for path in paths:
        if path.is_symlink() or not path.is_file():
            continue
        with path.open('rb') as stream:
            if stream.read(4) not in signatures:
                continue
        run(['codesign', '--force', *signing, path])
    for path in paths:
        if (
            path.is_dir()
            and not path.is_symlink()
            and path.suffix in {'.framework', '.app', '.bundle', '.xpc'}
        ):
            run(['codesign', '--force', *signing, path])
    with tempfile.TemporaryDirectory() as directory:
        entitlements = Path(directory) / 'EasyDiffraction.entitlements'
        entitlements.write_bytes(plistlib.dumps(APP_ENTITLEMENTS))
        run(['codesign', '--force', *signing, '--entitlements', entitlements, bundle])
    if macos_signing() and os.environ.get('EDI_NOTARISE_APP') == '1':
        notarise_signed_macos_app(bundle)
    else:
        run(['codesign', '--verify', '--deep', '--strict', bundle])


MACHO_MAGIC = frozenset({
    b'\xfe\xed\xfa\xce', b'\xfe\xed\xfa\xcf', b'\xce\xfa\xed\xfe', b'\xcf\xfa\xed\xfe',
    b'\xca\xfe\xba\xbe', b'\xbe\xba\xfe\xca', b'\xca\xfe\xba\xbf', b'\xbf\xba\xfe\xca',
})  # fmt: skip


# Claude Code and the Copilot CLI ship unmodified: release signing never touches them (ADR-0108).
VENDOR_RUNTIMES = ('libexec/edi/claude', 'libexec/edi/copilot')


def vendor_runtime(stage: Path, path: Path) -> bool:
    """True for a file inside a runtime that keeps its vendor's bytes and signature."""
    relative = path.relative_to(stage).as_posix()
    return any(relative == root or relative.startswith(root + '/') for root in VENDOR_RUNTIMES)


def release_executables(stage: Path) -> list[Path]:
    """The programs a release signs outside the macOS app bundle (edi ADR-0091).

    Windows: every .exe in the stage (the app, the assistant guard and the Codex runtime's
    helpers). macOS: every Mach-O file of the Codex runtime, which lives beside the app.
    Claude's and Copilot's binaries are left out.
    """
    if SYSTEM == 'windows':
        return sorted(
            path
            for path in stage.rglob('*.exe')
            if path.is_file() and not vendor_runtime(stage, path)
        )
    if SYSTEM != 'macos':
        return []
    found = []
    for path in sorted((stage / 'libexec').rglob('*')):
        if path.is_symlink() or not path.is_file() or vendor_runtime(stage, path):
            continue
        with path.open('rb') as stream:
            if stream.read(4) in MACHO_MAGIC:
                found.append(path)
    return found


def sign_release_executables(stage: Path) -> list[Path]:
    """Sign and verify the programs outside the app bundle; on a release only."""
    if not (macos_signing() or windows_signing()):
        return []
    executables = release_executables(stage)
    if not executables:
        raise RuntimeError('Signing found no executables to sign in the stage')
    for path in executables:
        if SYSTEM == 'windows':
            sign_windows(path)
        else:
            run(['codesign', '--force', *macos_signing_args(), path])
            run(['codesign', '--verify', '--strict', '--verbose=2', path])
    return executables


# Who signs each vendor binary, checked on release builds: codesign's first Authority line and
# signtool's "Issued to" name. The owner's trial confirms both at each new pin.
VENDOR_SIGNERS = {
    'claude': {
        'macos': 'Developer ID Application: Anthropic PBC (Q6L2SF6YDW)',
        'windows': 'Anthropic, PBC',
    },
    'copilot': {
        'macos': 'Developer ID Application: GitHub (VEKTX9H2N7)',
        'windows': 'GitHub, Inc.',
    },
}


def provisioned_prefix() -> Path:
    """The environment the runtime packages were installed into (cmake/assistant_runtime.cmake)."""
    value = os.environ.get('PIXI_ENVIRONMENT_PREFIX') or os.environ.get('CONDA_PREFIX')
    return Path(value) if value else Path(sys.prefix)


def vendor_pins(root: Path, prefix: Path) -> tuple[dict[str, str], str]:
    """The pinned member hashes of one vendor runtime and its executable's name.

    The package's input.json records them; its recipe checked the binary against its pin.
    """
    runtime = root.name
    identity = json.loads((root / 'edi-runtime.json').read_text(encoding='utf-8'))
    manifest = prefix / 'share/edi/assistant' / runtime / identity['version'] / 'input.json'
    if manifest.is_symlink() or not manifest.is_file():
        raise RuntimeError(f'The pinned {runtime} package is not installed: {manifest}')
    pins = json.loads(manifest.read_text(encoding='utf-8'))
    entrypoint = identity['entrypoint']
    if (
        pins.get('runtime') != runtime
        or pins.get('version') != identity['version']
        or not pins.get('files', {}).get(entrypoint)
        # Claude's download is the binary itself, so its pin is the binary's hash.
        or (runtime == 'claude' and pins['files'][entrypoint] != pins.get('archive_sha256'))
    ):
        raise RuntimeError(f'The staged {runtime} runtime does not match its pinned package')
    return pins['files'], entrypoint


def verify_vendor_signature(path: Path, signer: dict[str, str]) -> None:
    """The vendor's own signature, unchanged: codesign on macOS, signtool on Windows."""
    if SYSTEM == 'macos':
        run(['codesign', '--verify', '--strict', '--verbose=2', path])
        result = subprocess.run(
            ['codesign', '--display', '--verbose=2', str(path)],
            check=True, capture_output=True, text=True,
        )  # fmt: skip
        authorities = [
            line.removeprefix('Authority=')
            for line in (result.stdout + result.stderr).splitlines()
            if line.startswith('Authority=')
        ]
        if not authorities or authorities[0] != signer['macos']:
            raise RuntimeError(f'{path.name} is signed by {authorities}, not {signer["macos"]}')
    elif SYSTEM == 'windows':
        result = subprocess.run(
            [str(signtool()), 'verify', '/pa', '/v', str(path)],
            check=True, capture_output=True, text=True,
        )  # fmt: skip
        print(result.stdout, flush=True)
        if f'Issued to: {signer["windows"]}' not in result.stdout:
            raise RuntimeError(f'{path.name} is not signed by {signer["windows"]}')


def verify_vendor_runtimes(stage: Path, prefix: Path, *, signatures: bool) -> list[str]:
    """Check Claude's and Copilot's staged files against their pins (edi ADR-0108).

    On a release each binary must still carry its vendor's signature. Run after staging and again
    after signing.
    """
    checked = []
    for relative in VENDOR_RUNTIMES:
        root = stage / relative
        if not root.exists():
            continue
        if root.is_symlink() or not root.is_dir():
            raise RuntimeError(f'{relative} is not a staged directory')
        pins, entrypoint = vendor_pins(root, prefix)
        actual = {}
        for path in sorted(root.rglob('*')):
            if path.is_symlink():
                raise RuntimeError(f'{relative} holds a link: {path.name}')
            if path.is_file():
                actual[path.relative_to(root).as_posix()] = sha256(path)
        if actual != pins:
            raise RuntimeError(f'{relative} differs from its pinned package')
        if signatures:
            verify_vendor_signature(root / entrypoint, VENDOR_SIGNERS[root.name])
        checked.append(relative)
    return checked


def verify_assistant_payload(stage: Path, expected: Path) -> None:
    """Require the exact verified runtime membership and bytes after deployment/signing."""
    root = stage / 'libexec/edi/codex'
    actual = payload_manifest(root)
    wanted = json.loads(expected.read_text(encoding='utf-8'))
    if set(actual) != set(wanted) or any(
        actual[name].get('sha256') != digest for name, digest in wanted.items()
    ):
        raise RuntimeError('Deployment or signing changed the verified assistant runtime')


def release_identity(version: str | None, release_plan: Path | None) -> dict:
    """Resolve prepared metadata against the current source before starting any compilation."""
    source_commit = subprocess.check_output(
        ['git', '-C', str(ROOT), 'rev-parse', 'HEAD'], text=True
    ).strip()
    history_hash = None
    if release_plan:
        release_plan = release_plan.resolve()
        release = read_release_plan(release_plan, source_commit)
        if version and version != release['version']:
            raise RuntimeError('Explicit version disagrees with the prepared release')
        version = release['version']
        history_hash = sha256(release_plan / 'release-history.json')
    return {
        'commit': source_commit,
        'version': version,
        'history_hash': history_hash,
        'plan': release_plan,
    }


def resolve_qt_prefix(qt: Path | None) -> Path:
    """Resolve the native Qt installation from the locked packaging environment."""
    if qt is None:
        value = os.environ.get('PIXI_ENVIRONMENT_PREFIX') or os.environ.get('CONDA_PREFIX')
        if not value:
            raise RuntimeError('Specify the installed Qt prefix')
        qt = Path(value)
    qt = qt.resolve()
    return qt / 'Library' if SYSTEM == 'windows' else qt


def released_notes() -> str | None:
    """The release notes file at the newest release tag, or None when that release had none."""
    tags = subprocess.check_output(
        ['git', '-C', str(ROOT), 'tag', '--list', 'v*'], text=True
    ).split()
    releases = [tag for tag in tags if is_version(tag[1:])]
    if not releases:
        raise RuntimeError('A test build needs the release tags: fetch them first')
    release = max(releases, key=lambda tag: version_key(tag[1:]))
    shown = subprocess.run(
        ['git', '-C', str(ROOT), 'show', f'{release}:{NEXT_NOTES}'],
        capture_output=True,
        encoding='utf-8',
        check=False,
    )
    return shown.stdout if shown.returncode == 0 else None


def write_preview_history(work: Path, version: str, commit: str) -> Path:
    """A test build's history: its notes list only what changed since the last release."""
    history = work / 'preview-history.json'
    current = (ROOT / NEXT_NOTES).read_text(encoding='utf-8')
    notes = preview_notes(current, released_notes())
    date = (
        os.environ.get('EDI_INSTALLER_PREVIEW_DATE')
        or datetime.datetime.now(datetime.UTC).date().isoformat()
    )
    history.write_text(
        json.dumps(
            {
                'schema': 'edi.preview-releases/1',
                'sequence': 'calendar',
                'releases': [
                    {
                        'version': version,
                        'date': date,
                        'commit': commit,
                        'notes': notes,
                    }
                ],
            },
            indent=2,
        )
        + '\n',
        encoding='utf-8',
        newline='\n',
    )
    return history


def acquire_sdk(crysta: Path) -> Path:
    """Acquire and verify the one pinned SDK against the actual packaging lock."""
    sdk_platform = {'linux': 'linux-64', 'macos': 'osx-arm64', 'windows': 'win-64'}[SYSTEM]
    environment = dict(os.environ)
    if SYSTEM == 'macos':
        environment.setdefault('MACOSX_DEPLOYMENT_TARGET', '14.0')
    output = subprocess.check_output(
        [
            sys.executable,
            ROOT / 'tools/ci/crysta_sdk.py',
            'fetch',
            '--platform',
            sdk_platform,
            '--lockfile',
            ROOT / 'tools/installer/pixi.lock',
            '--environment',
            'default',
        ],
        text=True,
        env=environment,
    )
    print(output, end='', flush=True)
    prefix = Path(output.splitlines()[-1])
    manifest = json.loads((prefix / 'share/crysta-sdk/manifest.json').read_text())
    if manifest['source_sha'] != crysta_commit(crysta):
        raise RuntimeError('The installer source does not match its qualified Crysta SDK')
    return prefix


def check_windows_code_page(stage: Path) -> None:
    """Windows: edi's own programs run with UTF-8 as their code page (ADR-0113).

    The assistant runtime's programs are not edi's.
    """
    if SYSTEM == 'windows':
        own = [stage / 'bin/EasyDiffraction.exe', *sorted(stage.rglob('edi_*.exe'))]
        run([sys.executable, ROOT / 'tools/ci/windows_manifest.py', *own])


def common_flags() -> list[str]:
    """The CMake flags the CLI, the wheel and the app builds share."""
    common = [
        '-G',
        'Ninja',
        '-DCMAKE_BUILD_TYPE=Release',
        f'-DPython_EXECUTABLE={sys.executable}',
        '-DCMAKE_OSX_DEPLOYMENT_TARGET=' + os.environ.get('MACOSX_DEPLOYMENT_TARGET', '14.0'),
        # edi's own C++ warnings as errors when CI asks (ADR-0093), MSVC's /W4 set on Windows.
        '-DEDI_WERROR=' + os.environ.get('EDI_WERROR', 'OFF'),
    ]
    if SYSTEM == 'windows':
        common.extend([
            '-DCMAKE_CXX_FLAGS=' + WINDOWS_CXX_FLAGS,
            '-DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL',
        ])
    return common


def build_cli_only(crysta: Path, work: Path, version: str) -> None:
    """Build and qualify only the CLI and the wheel, as the Tests nightly does.

    It takes the newest NumPy, so one that breaks the wheel shows here before a release pins it.
    """
    from standalone_cli import build_cli  # noqa: PLC0415 - versioned packaging only

    identity = release_identity(version, None)
    crysta, work = crysta.resolve(), work.resolve()
    if not (crysta / 'include/crysta/model.hpp').is_file():
        raise RuntimeError('The crysta source checkout is missing')
    prefix = acquire_sdk(crysta)
    build_cli(
        prefix,
        work,
        common_flags(),
        version,
        identity['commit'],
        PLATFORM_ID,
        newest_numpy=True,
    )


def build(  # noqa: PLR0915 - the build's steps in order, each one call
    crysta: Path,
    work: Path,
    qt: Path | None,
    patchelf: Path | None,
    version: str | None = None,
    release_plan: Path | None = None,
    collection: Path | None = None,
) -> None:
    identity = release_identity(version, release_plan)
    version, release_plan = identity['version'], identity['plan']
    crysta, work = crysta.resolve(), work.resolve()
    if not (crysta / 'include/crysta/model.hpp').is_file():
        raise RuntimeError('The crysta source checkout is missing')
    if (work / 'stage').exists():
        raise RuntimeError('Stage already exists; choose a fresh build directory')
    qt = resolve_qt_prefix(qt)
    prefix = acquire_sdk(crysta)
    app, stage = work / 'app', work / 'stage'
    common = common_flags()
    if version:
        from standalone_cli import build_cli  # noqa: PLC0415 - versioned packaging only

        build_cli(prefix, work, common, version, identity['commit'], PLATFORM_ID)
    options = [
        '-DEDI_BUILD_APP=ON',
        '-DEDI_BUILD_BINDINGS=OFF',
        '-DEDI_DEPLOY_APP=ON',
        f'-DCMAKE_PREFIX_PATH={prefix.as_posix()};{qt.as_posix()}',
    ]
    history = (
        release_plan / 'release-history.json' if release_plan else ROOT / 'data/releases.json'
    )
    if version and not release_plan:
        history = write_preview_history(work, version, identity['commit'])
    options.extend([
        f'-DEDI_RELEASE_VERSION={version or ""}',
        f'-DEDI_INSTALLER_CALENDAR_PREVIEW={"ON" if version and not release_plan else "OFF"}',
        f'-DEDI_RELEASE_HISTORY={history.as_posix()}',
        # The data collection's offline copy, installed with the app (edi ADR-0068).
        f'-DEDI_BUNDLED_COLLECTION={collection.resolve().as_posix() if collection else ""}',
    ])
    run(['cmake', '-S', ROOT, '-B', app, *common, *options])
    run([sys.executable, ROOT / 'tools/ci/compile_large.py', app, 'edi_app'])
    run(['cmake', '--build', app, '--target', 'edi_app', '--parallel', '4'])
    run([
        'cmake',
        '--install',
        app,
        '--component',
        'desktop',
        '--prefix',
        stage,
        *(['--strip'] if SYSTEM == 'linux' else []),
    ])
    if SYSTEM == 'windows':
        copy_windows_compiler_runtime(qt.parent, stage)
        run([
            'cmake',
            f'-DSTAGE={stage.as_posix()}',
            f'-DPREFIX={qt.parent.as_posix()}',
            '-P',
            ROOT / 'tools/installer/windows-runtime.cmake',
        ])
    if SYSTEM == 'linux':
        if not patchelf:
            found = shutil.which('patchelf')
            if not found:
                raise RuntimeError('Linux deployment requires the patchelf build tool')
            patchelf = Path(found)
        relocate_linux(stage, patchelf, qt)
        strip_linux_cpp_debug(stage, qt / 'bin/strip')
    collect_notices(stage, qt, crysta, work / 'licence-inputs')
    if SYSTEM == 'macos':
        check_microphone_use()
        for name in drop_media_plugins(stage / 'EasyDiffraction.app'):
            print('left out with the unused plugins:', name, flush=True)
        drop_macos_build_rpaths(stage / 'EasyDiffraction.app')
        check_macos_load_paths(stage / 'EasyDiffraction.app')
        sign_macos_app(stage / 'EasyDiffraction.app')
    # The runtime's upstream bytes are checked before the release signature changes them.
    verify_assistant_payload(stage, app / 'app/assistant-runtime-installed.json')
    release = macos_signing() or windows_signing()
    verify_vendor_runtimes(stage, provisioned_prefix(), signatures=release)
    sign_release_executables(stage)
    verify_vendor_runtimes(stage, provisioned_prefix(), signatures=release)
    check_windows_code_page(stage)
    # The voice component's model, which package.py moves out of the app's payload (ADR-0107).
    stage_voice_model(stage)
    (stage / 'bundle-audit.json').write_text(
        json.dumps(audit_bundle(stage), indent=2) + '\n', encoding='utf-8'
    )
    if release_plan and sha256(release_plan / 'release-history.json') != identity['history_hash']:
        raise RuntimeError('Release history changed while the application was built')
    (stage / 'build-inputs.json').write_text(
        json.dumps(
            {
                'crysta_commit': crysta_commit(crysta),
                'crysta_sdk_manifest_sha256': sha256(prefix / 'share/crysta-sdk/manifest.json'),
                'crysta_library_sha256': sha256(
                    prefix
                    / ('lib/crysta_core.lib' if SYSTEM == 'windows' else 'lib/libcrysta_core.a')
                ),
                'platform': SYSTEM,
                'architecture': platform.machine(),
                'edi_commit': identity['commit'],
                'release_version': version,
                'release_history_sha256': identity['history_hash'],
            },
            indent=2,
        )
        + '\n'
    )


def crysta_commit(crysta: Path) -> str:
    """The crysta commit built: an exported source names it in CRYSTA_SOURCE_SHA, else git does."""
    named = crysta / 'CRYSTA_SOURCE_SHA'
    if named.is_file():
        return named.read_text(encoding='utf-8').strip()
    return subprocess.check_output(
        ['git', '-C', str(crysta), 'rev-parse', 'HEAD'], text=True
    ).strip()


def check_compiler(crysta: Path, work: Path) -> None:
    """Run the engine's exported compiler checks with the exact packaging interpreter."""
    source, target = crysta.resolve() / 'compiler-checks', work.resolve() / 'compiler-checks'
    if not (source / 'CMakeLists.txt').is_file():
        raise RuntimeError('The engine checkout does not expose its compiler check interface')
    environment = None
    if SYSTEM == 'windows':
        environment = {
            **os.environ,
            'CXXFLAGS': WINDOWS_CXX_FLAGS,
            'CMAKE_PREFIX_PATH': os.pathsep.join(
                filter(None, [str(resolve_qt_prefix(None)), os.environ.get('CMAKE_PREFIX_PATH')])
            ),
        }
    run(
        [
            'cmake',
            '-G',
            'Ninja',
            '-S',
            source,
            '-B',
            target,
            f'-DPython_EXECUTABLE={sys.executable}',
        ],
        env=environment,
    )
    run(['cmake', '--build', target, '--target', 'check', '--parallel', '4'], env=environment)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--check-compiler', action='store_true')
    parser.add_argument('--crysta-source', type=Path, required=True)
    parser.add_argument('--work', type=Path, required=True)
    parser.add_argument('--qt-prefix', type=Path)
    parser.add_argument('--patchelf', type=Path)
    parser.add_argument(
        '--version',
        default=os.environ.get('EDI_INSTALLER_PREVIEW_VERSION') or None,
        help='Calendar version used by the app and installer',
    )
    parser.add_argument(
        '--release-plan', type=Path, default=os.environ.get('EDI_RELEASE_PLAN') or None
    )
    parser.add_argument(
        '--cli-only',
        action='store_true',
        help='Build and qualify only the CLI and the wheel; needs --version',
    )
    parser.add_argument(
        '--collection',
        type=Path,
        help='A copy of the edi-data collection installed as the offline copy',
    )
    args = parser.parse_args()
    if args.check_compiler:
        check_compiler(args.crysta_source, args.work)
        return
    if args.cli_only:
        if not args.version:
            parser.error('--cli-only needs --version')
        build_cli_only(args.crysta_source, args.work, args.version)
        return
    build(
        args.crysta_source,
        args.work,
        args.qt_prefix,
        args.patchelf,
        args.version,
        args.release_plan,
        args.collection,
    )


if __name__ == '__main__':
    main()
