# SPDX-License-Identifier: BSD-3-Clause
"""Pack and verify the Linux and macOS app test executables (ADR-0121)."""

from __future__ import annotations

import argparse
import json
import os
import platform
import re
import sys
import tarfile
from pathlib import Path, PurePosixPath

from edi_native import git, sha256

ROOT = Path(__file__).resolve().parents[2]
ARTIFACT = ROOT / 'build/edi-app-artifact'
SDK = ROOT / 'build/crysta-prefix-app/share/crysta-sdk/manifest.json'
APP_HOST = 'build/app/app/edi_app'
APP_BUILD_MARKER = re.compile(rb'edi-build-commit:([0-9a-f]{40})([^\n]*)\n')
# Small test programs of the Linux nightly (tools/ci/app-test-programs.sh), not built on macOS.
LINUX_TESTS = (
    (
        'build/app/app/edi_first_use_tests',
        'build/app/app/edi_time_left_tests',
        'build/app/app/edi_scan_refresh_tests',
        'build/app/app/edi_chart_hover_tests',
        'build/app/app/edi_chart_area_tests',
        'build/app/app/edi_linked_structure_calculation_tests',
        'build/app/app/edi_desktop_update_tests',
    )
    if sys.platform == 'linux'
    else ()
)
PROGRAMS = (
    APP_HOST,
    'build/app/app/edi_app_tests',
    'build/app/app/edi_app_ui_compare',
    'build/app/app/edi_assistant_guard',
    'build/app/app/edi_assistant_lifetime_host',
    'build/app/app/edi_assistant_lifetime_fixture',
    'build/app/app/edi_trial_lock_tests',
    'build/app/app/edi_load_attempt_tests',
    'build/app/app/edi_online_search_tests',
    'build/app/app/edi_scan_save_tests',
    'build/app/app/edi_voice_input_tests',
    'build/app/app/edi_audio_capture_tests',
    'build/app/app/edi_assistant_ui_tests',
    *LINUX_TESTS,
    'build/app/assistant-ui-probe/assistant_collection_probe',
    'build/app/assistant-ui-probe/assistant_independent_lock',
    'build/app/assistant-ui-probe/assistant_misfit_probe',
    'build/app/assistant-ui-probe/assistant_real_owner_probe',
    'build/app/assistant-ui-probe/assistant_research_probe',
    'build/app/cli/easydiffraction',
    'build/onboarding-native/log_probe',
    'build/onboarding-native/payload_probe',
    'build/onboarding-native/geometry_probe',
    'build/onboarding-native/error_boundary_probe',
    'build/settings-identity/settings_identity_probe',
)
RECEIPTS = (
    'build/onboarding-native/log_probe.identity.json',
    'build/onboarding-native/payload_probe.identity.json',
    'build/onboarding-native/geometry_probe.identity.json',
    'build/onboarding-native/error_boundary.identity.json',
    'build/onboarding-native/web_control_geometry.inc',
    'build/onboarding-native/application_provider.inc',
    'build/settings-identity/identity.json',
    'build/settings-identity/settings_provider.inc',
    'build/settings-identity/settings_provider.sha256',
)
DESKTOP = 'build/edi-app-install'
# The pinned GUI base, whole: CMake refuses a folder that holds only a part of it, and the system
# tests that build an observer of the app configure with this copy.
GUI_BASE = 'build/app/_deps/gui_components-src/src'
RUNTIME_DIR = 'build/app/app'
RUNTIME_TARGETS = {
    'linux': ('x86_64-unknown-linux-musl', 'linux-x64'),
    'darwin': ('aarch64-apple-darwin', 'darwin-arm64'),
}
RUNTIME_RECEIPTS = {
    'assistant-runtime': ('codex-package.json', 'bin/codex-app-server'),
    'claude-runtime': ('edi-runtime.json', 'claude'),
    'copilot-runtime': ('edi-runtime.json', 'copilot'),
}
RUNTIME_STAGE = re.compile(r'runtime-[0-9a-f]{64}')
OBSERVER = (
    'build/tutorial-transactions',
    'build/tutorial-transactions/receipt.json',
    'build/tutorial-transactions/inputs.tar',
)


def fonts() -> tuple[str, ...]:
    """The pinned GUI-base font files the consuming glyph check names."""
    sys.path.insert(0, str(ROOT / 'tools/checks'))
    import display_glyphs  # noqa: PLC0415

    return tuple(
        sorted({
            path.relative_to(display_glyphs.ROOT).as_posix()
            for family in display_glyphs.FONTS.values()
            for path in family
            if path.is_relative_to(display_glyphs.BASE_FONTS)
        })
    )


def identity(run: str, attempt: str) -> dict:
    """Bind the app to the same build and runner inputs before it can execute."""
    if not (run.isdecimal() and attempt.isdecimal() and int(attempt) >= 1):
        raise ValueError('app artifact needs a producer run and attempt')
    if sys.platform not in {'linux', 'darwin'} or os.environ.get('PIXI_ENVIRONMENT_NAME') != 'app':
        raise ValueError('app artifact needs the locked Linux or macOS app environment')
    if Path(os.environ.get('GITHUB_WORKSPACE', '')).resolve() != ROOT:
        raise ValueError('app artifact needs its own GitHub workspace')
    packages = sorted(item.name for item in (Path(sys.prefix) / 'conda-meta').glob('*.json'))
    host_mac = platform.mac_ver()[0].split('.')[0]
    abi = platform.libc_ver()[1] if sys.platform == 'linux' else host_mac
    crysta = os.environ.get('CRYSTA_SOURCE_SHA')
    if not packages or not abi or json.loads(SDK.read_text())['source_sha'] != crysta:
        raise ValueError('app artifact needs an observed runtime ABI, package set and crysta SDK')
    return {
        'schema': 2,
        'run': run,
        'attempt': attempt,
        'workspace': str(ROOT),
        'source': git('rev-parse', 'HEAD'),
        'tree': git('rev-parse', 'HEAD^{tree}'),
        'version': git('describe', '--tags', '--always'),
        'lock': sha256(ROOT / 'pixi.lock'),
        'packages': packages,
        'target': [sys.platform, platform.machine(), abi],
        'crysta_sha': crysta,
        'crysta_sdk': sha256(SDK),
    }


def all_files(folder: str) -> list[str]:
    """The staged regular files only, never build trees or checkout contents."""
    root = ROOT / folder
    if not root.is_dir() or root.is_symlink():
        raise ValueError(f'app artifact is missing {folder}')
    return [
        item.relative_to(ROOT).as_posix()
        for item in sorted(root.rglob('*'))
        if not item.is_dir() or item.is_symlink()
    ]


def runtime_bases() -> dict[str, str]:
    """The configured runtime cache directories that the app binaries use."""
    codex, vendor = RUNTIME_TARGETS[sys.platform]
    return {
        name: f'{RUNTIME_DIR}/{name}/{codex if name == "assistant-runtime" else vendor}'
        for name in RUNTIME_RECEIPTS
    }


def runtime_member(name: str) -> str:
    """Return the provider whose qualified stage contains this path."""
    path = PurePosixPath(name)
    if len(path.parts) < 7 or not RUNTIME_STAGE.fullmatch(path.parts[5]):
        return ''
    provider = path.parts[3]
    scope = '/'.join(path.parts[:5])
    return provider if runtime_bases().get(provider) == scope else ''


def check_runtimes(files: dict[str, int]) -> None:
    """Each runtime has one publication with its identity and executable."""
    for provider, (receipt, entrypoint) in RUNTIME_RECEIPTS.items():
        stages = {
            '/'.join(PurePosixPath(name).parts[:6])
            for name in files
            if runtime_member(name) == provider
        }
        if not stages and provider != 'assistant-runtime':
            continue
        if len(stages) != 1:
            raise ValueError(f'app artifact needs one qualified {provider} publication')
        stage = next(iter(stages))
        if f'{stage}/{receipt}' not in files or not files.get(f'{stage}/{entrypoint}', 0) & 0o100:
            raise ValueError(f'app artifact is missing the {provider} receipt or executable')


def staged_runtimes() -> list[str]:
    """List and check the runtime files in the local build tree."""
    files = [
        name
        for base in runtime_bases().values()
        for stage in sorted((ROOT / base).glob('runtime-*'))
        if RUNTIME_STAGE.fullmatch(stage.name)
        for name in all_files(stage.relative_to(ROOT).as_posix())
    ]
    check_runtimes({name: (ROOT / name).stat().st_mode for name in files})
    return files


def check_app_source(executable: bytes, source: str) -> None:
    """The watchdog requires the host's own clean build identity before it runs."""
    if set(APP_BUILD_MARKER.findall(executable)) != {(source.encode('ascii'), b'')}:
        raise ValueError(f'app artifact host lacks the clean build identity for {source}')


def pack(run: str, attempt: str, *, observer: bool) -> None:
    record = identity(run, attempt)
    for name in PROGRAMS:
        if not os.access(ROOT / name, os.X_OK):
            raise ValueError(f'app artifact is missing executable {name}')
    check_app_source((ROOT / APP_HOST).read_bytes(), record['source'])
    files = [*PROGRAMS, *RECEIPTS, *all_files(GUI_BASE), *staged_runtimes()]
    if sys.platform == 'linux':
        files += all_files(DESKTOP)
    if observer:
        files += all_files(OBSERVER[0])
    ARTIFACT.mkdir(parents=True, exist_ok=True)
    payload = ARTIFACT / 'payload.tar'
    with tarfile.open(payload, 'w') as archive:
        for name in files:
            path = ROOT / name
            if not path.is_file() or path.is_symlink():
                raise ValueError(f'app artifact is missing regular file {name}')
            archive.add(path, arcname=name, recursive=False)
    record |= {'observer': observer, 'digest': sha256(payload)}
    (ARTIFACT / 'manifest.json').write_text(json.dumps(record, indent=2) + '\n', encoding='utf-8')
    print(f'app artifact: packed {record["source"]} from {run}/{attempt}')


def verify_member(member: tarfile.TarInfo, data_files: tuple[str, ...], *, observer: bool) -> bool:
    path = PurePosixPath(member.name)
    normalized = (
        not path.is_absolute() and '..' not in path.parts and path.as_posix() == member.name
    )
    if not normalized or not member.isfile():
        return False
    if member.name in PROGRAMS:
        return bool(member.size and member.mode & 0o100)
    return (
        member.name in data_files
        or bool(runtime_member(member.name))
        or PurePosixPath(GUI_BASE) in path.parents
        or (sys.platform == 'linux' and PurePosixPath(DESKTOP) in path.parents)
        or (observer and PurePosixPath(OBSERVER[0]) in path.parents)
    )


def restore(folder: Path, run: str, attempt: str, *, observer: bool) -> None:
    """Check all paths and bytes before extracting the app and its prerequisites."""
    record = json.loads((folder / 'manifest.json').read_text(encoding='utf-8'))
    payload = folder / 'payload.tar'
    has_observer = record.pop('observer')
    if not isinstance(has_observer, bool) or (observer and not has_observer):
        raise ValueError('app artifact does not carry the required observer')
    expected = identity(run, attempt) | {'digest': sha256(payload)}
    # A release tag set after the build renames the same commit, so the name stays the producer's.
    differences = sorted(
        key
        for key in (record.keys() | expected.keys()) - {'version'}
        if record.get(key) != expected.get(key)
    )
    if differences:
        raise ValueError(
            'app artifact inputs differ from the producer checkout, SDK or runtime: '
            + ', '.join(differences)
        )
    data_files = RECEIPTS + fonts()
    required = set(PROGRAMS + data_files)
    if has_observer:
        required.update(OBSERVER[1:])
    with tarfile.open(payload, 'r:') as archive:
        members = archive.getmembers()
        names = {member.name for member in members}
        if (
            not required <= names
            or len(names) != len(members)
            or not all(
                verify_member(member, data_files, observer=has_observer) for member in members
            )
            or (
                sys.platform == 'linux'
                and not any(PurePosixPath(DESKTOP) in PurePosixPath(n).parents for n in names)
            )
        ):
            raise ValueError('app artifact does not contain its exact executable and receipt set')
        check_runtimes({member.name: member.mode for member in members})
        host = archive.extractfile(APP_HOST)
        if host is None:
            raise ValueError('app artifact is missing the app host')
        with host:
            check_app_source(host.read(), expected['source'])
        archive.extractall(ROOT, members=members, filter='data')
    print(f'app artifact: restored {record["source"]} from {run}/{attempt}')


def run_command(args: argparse.Namespace) -> None:
    """Use the shared artifact checks from the command line."""
    match args.command:
        case 'targets':
            print(' '.join(Path(name).name for name in PROGRAMS if name.startswith('build/app/')))
        case 'pack':
            pack(args.run, args.attempt, observer=args.observer)
        case 'check-runtimes':
            staged_runtimes()
        case 'restore':
            restore(args.folder, args.run, args.attempt, observer=args.observer)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('command', choices=['pack', 'restore', 'targets', 'check-runtimes'])
    parser.add_argument('--run', default=os.environ.get('GITHUB_RUN_ID', ''))
    parser.add_argument('--attempt', default=os.environ.get('GITHUB_RUN_ATTEMPT', ''))
    parser.add_argument('--folder', type=Path, default=ARTIFACT)
    parser.add_argument('--observer', action='store_true')
    try:
        run_command(parser.parse_args())
    except (OSError, KeyError, TypeError, ValueError, tarfile.TarError) as error:
        raise SystemExit(f'app artifact: {error}') from error


if __name__ == '__main__':
    main()
