# SPDX-License-Identifier: BSD-3-Clause
"""Assess the qualified macOS build, then exercise the public update and app capture."""

import argparse
import hashlib
import json
import os
import plistlib
import re
import signal
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET  # noqa: S405 - component_version refuses DTDs
from contextlib import suppress
from pathlib import Path
from typing import TextIO

ROOT = Path(__file__).resolve().parents[2]
BASELINE = '26.18'
APP_COMPONENT = 'org.easydiffraction.app'
RELEASE_FILES = f'https://github.com/enhantica/edi/releases/download/v{BASELINE}'


def run(args: list[str], seconds: int, log: TextIO, *, capture: bool = False) -> str:
    """Bound a command and its process group, retaining its diagnostic output."""
    log.write(f'$ {args[0]} (timeout {seconds}s)\n')
    log.flush()
    with subprocess.Popen(
        args, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE if capture else log,
        stderr=subprocess.STDOUT, start_new_session=True, text=True,
    ) as process:  # fmt: skip
        try:
            output, _ = process.communicate(timeout=seconds)
        except subprocess.TimeoutExpired as error:
            with suppress(ProcessLookupError):
                os.killpg(process.pid, signal.SIGKILL)
            process.wait()
            raise RuntimeError(f'{args[0]} timed out after {seconds} seconds') from error
    if output:
        log.write(output)
        log.flush()
    if process.returncode:
        raise RuntimeError(f'{args[0]} exited {process.returncode}')
    return output or ''


def fetch(url: str, output: Path, seconds: int, log: TextIO) -> None:
    """Read one public URL within its command deadline, following release redirects."""
    run([
        'curl', '--fail', '--location', '--silent', '--show-error',
        '--max-time', str(seconds), '--output', str(output), url,
    ], seconds + 5, log)  # fmt: skip


def sha256(path: Path) -> str:
    """Hash a local download or installed executable without loading it into memory."""
    with path.open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def executable(app: Path) -> Path:
    """Return the executable named by the macOS bundle."""
    with (app / 'Contents/Info.plist').open('rb') as stream:
        name = plistlib.load(stream)['CFBundleExecutable']
    return app / 'Contents/MacOS' / name


def component_version(registry: Path, element: str) -> str:
    """Read the application version from the IFW registry or Updates.xml."""
    xml = registry.read_bytes()
    if b'<!DOCTYPE' in xml or b'<!ENTITY' in xml:
        raise RuntimeError(f'Unexpected DTD in {registry.name}')
    root = ET.fromstring(xml)  # noqa: S314 - DTDs refused above
    versions = [
        item.findtext('Version') for item in root.findall(element)
        if item.findtext('Name') == APP_COMPONENT
    ]  # fmt: skip
    if len(versions) != 1 or not versions[0]:
        raise RuntimeError(f'Expected one application component in {registry.name}')
    return versions[0]


def public_repository() -> tuple[str, str]:
    """The same testing feed and IFW repository the app and installer advertise."""
    distribution = json.loads((ROOT / 'data/distribution.json').read_text(encoding='utf-8'))
    base = distribution['primary_base']
    repository = distribution['repository_paths']['testing'].format(platform='macos-arm64')
    return base + 'releases/testing-v2.json', base + repository


def verify_live_feed(version: str, folder: Path, log: TextIO) -> str:
    """Require the published feed and macOS repository to identify this test build."""
    feed, repository = public_repository()
    history = folder / 'testing-v2.json'
    updates = folder / 'Updates.xml'
    fetch(feed, history, 12, log)
    records = json.loads(history.read_text(encoding='utf-8'))['releases']
    if not records or records[0]['version'] != version:
        raise RuntimeError(f'The public testing feed does not offer {version}')
    fetch(repository + 'Updates.xml', updates, 12, log)
    offered = component_version(updates, 'PackageUpdate')
    if offered != version:
        raise RuntimeError(
            f'The public macOS testing repository offers {offered}, expected {version}'
        )
    return repository


def wait_for_public_feed(version: str, folder: Path, log: TextIO) -> None:
    """Allow the download deployment a finite window, without holding a macOS runner."""
    deadline = time.monotonic() + 20 * 60
    while True:
        try:
            verify_live_feed(version, folder, log)
        except (RuntimeError, ValueError, KeyError, ET.ParseError) as error:
            if time.monotonic() >= deadline:
                raise RuntimeError(
                    f'Public testing feed never offered {version}: {error}'
                ) from error
            print(f'Waiting for testing feed: {error}', flush=True)
            time.sleep(20)
        else:
            print(f'Public feed and macOS repository offer {version}', flush=True)
            return


def install_stable(work: Path, target: Path, quarantine: str, log: TextIO) -> None:
    """Install the public 26.18 offline DMG per user, with browser-style quarantine."""
    name = f'EasyDiffraction-Offline-{BASELINE}-macOS-arm64.dmg'
    dmg = work / name
    sums = work / 'SHA256SUMS'
    fetch(f'{RELEASE_FILES}/SHA256SUMS', sums, 20, log)
    fetch(f'{RELEASE_FILES}/{name}', dmg, 240, log)
    hashes = [
        line.split()[0] for line in sums.read_text(encoding='utf-8').splitlines()
        if len(line.split()) == 2 and line.split()[1] == name
    ]  # fmt: skip
    if hashes != [sha256(dmg)]:
        raise RuntimeError(f'Public installer checksum mismatch: {name}')
    run(['xattr', '-w', 'com.apple.quarantine', quarantine, str(dmg)], 10, log)
    mount = work / 'mount'
    mount.mkdir()
    mount_command = [
        'hdiutil', 'attach', '-nobrowse', '-readonly', '-mountpoint', str(mount), str(dmg),
    ]  # fmt: skip
    run(mount_command, 45, log)
    installer = work / 'EasyDiffraction Installer.app'
    try:
        run(['ditto', str(mount / installer.name), str(installer)], 90, log)
    finally:
        run(['hdiutil', 'detach', str(mount)], 30, log)
    run(['xattr', '-w', 'com.apple.quarantine', quarantine, str(installer)], 10, log)
    run([
        str(executable(installer)), '--root', str(target), '--verbose',
        '--accept-licenses', '--default-answer', '--confirm-command', 'install',
    ], 360, log)  # fmt: skip


def assess(app: Path, quarantine: str, log: TextIO) -> None:
    """Require the quarantined bundle's signature and notarized Gatekeeper acceptance."""
    run(['xattr', '-w', 'com.apple.quarantine', quarantine, str(app)], 10, log)
    run(['codesign', '--verify', '--deep', '--strict', '--verbose=2', str(app)], 45, log)
    output = run(['spctl', '-a', '-vvv', '--type', 'execute', str(app)], 45, log, capture=True)
    if 'source=Notarized Developer ID' not in output.splitlines():
        raise RuntimeError('Gatekeeper did not accept a Notarized Developer ID build')


def capture_app(app: Path, version: str, evidence: Path, log: TextIO) -> None:
    """Launch via Gatekeeper and require the app's own startup receipt and window capture."""
    capture = evidence / 'window'
    receipt_path = capture / 'result.json'
    launch_deadline = time.monotonic() + 60
    run([
        '/usr/bin/open', '-n', '--stdout', str(evidence / 'app-stdout.log'),
        '--stderr', str(evidence / 'app-stderr.log'),
        str(app), '--args', '--testmode', str(capture),
    ], 20, log)  # fmt: skip
    # The app writes the receipt after saving the PNG. LaunchServices need not wait for app exit.
    while True:
        try:
            receipt = json.loads(receipt_path.read_text(encoding='utf-8'))
        except (FileNotFoundError, json.JSONDecodeError) as error:
            remaining = launch_deadline - time.monotonic()
            if remaining <= 0:
                raise RuntimeError('No readable app startup receipt after 60 seconds') from error
            time.sleep(min(0.25, remaining))
        else:
            break
    picture = capture / 'window.png'
    if (
        not isinstance(receipt, dict)
        or receipt.get('app_version') != version
        or receipt.get('passed') is not True
    ):
        raise RuntimeError(f'The app startup receipt does not pass for {version}')
    with picture.open('rb') as stream:
        if stream.read(8) != b'\x89PNG\r\n\x1a\n':
            raise RuntimeError('The app did not write a valid PNG header')
    print(f'{version} wrote its startup receipt and window capture', flush=True)


def round_trip(version: str, evidence: Path, local: Path | None, log: TextIO) -> None:
    """Update using the local rehearsal repository or the live user-facing repository."""
    runner_temp = os.environ.get('RUNNER_TEMP')
    with tempfile.TemporaryDirectory(prefix='macos-test-build-', dir=runner_temp) as temp:
        work = Path(temp)
        target = work / 'installed'
        registry = target / 'components.xml'
        quarantine = f'0081;{int(time.time()):x};GitHub Actions;'
        if local is None:
            repository = verify_live_feed(version, work, log)
        else:
            if component_version(local / 'Updates.xml', 'PackageUpdate') != version:
                raise RuntimeError(f'Qualified repository does not offer {version}')
            repository = local.resolve().as_uri() + '/'
        install_stable(work, target, quarantine, log)
        installed = component_version(registry, 'Package')
        if installed != BASELINE:
            raise RuntimeError(f'Installed {installed}, expected {BASELINE}')
        app = target / 'EasyDiffraction.app'
        before = sha256(executable(app))
        if local is None:
            # The Preferences switch writes the same installation-scoped choice (ADR-0071).
            (target / 'update-channel.txt').write_bytes(b'testing\n')
        # 26.18 can read the stored choice in the app. Its Maintenance Tool predates the
        # checkbox, so headless IFW explicitly adds the public testing repository.
        option = '--add-temp-repository' if local is None else '--set-temp-repository'
        run([
            str(executable(target / 'MaintenanceTool.app')), option, repository, '--verbose',
            '--accept-licenses', '--default-answer', '--confirm-command', 'update',
        ], 480, log)  # fmt: skip
        updated = component_version(registry, 'Package')
        if updated != version or before == sha256(executable(app)):
            raise RuntimeError(
                f'Updated component reports {updated}. Expected a new {version} executable.'
            )
        assess(app, quarantine, log)
        print(f'{BASELINE} updated to {updated}: Notarized Developer ID accepted', flush=True)
        if local is None:
            capture_app(app, version, evidence, log)


def main() -> None:
    """Run one CI phase with its exact, recorded release identity."""
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('version')
    parser.add_argument('evidence', type=Path)
    phase = parser.add_mutually_exclusive_group()
    phase.add_argument('--qualified-repository', type=Path)
    phase.add_argument('--wait-for-feed', action='store_true')
    args = parser.parse_args()
    if not re.fullmatch(r'[1-9][0-9]\.[1-9][0-9]*\.[1-9][0-9]*', args.version):
        parser.error('expected a YY.N.P test build version')
    evidence = args.evidence.resolve()
    evidence.mkdir(parents=True, exist_ok=True)
    with (evidence / 'round-trip.log').open('w', encoding='utf-8') as log:
        try:
            if args.wait_for_feed:
                with tempfile.TemporaryDirectory() as temp:
                    wait_for_public_feed(args.version, Path(temp), log)
            else:
                round_trip(args.version, evidence, args.qualified_repository, log)
        except (OSError, ValueError, KeyError, RuntimeError, ET.ParseError) as error:
            log.write(f'FAIL: {error}\n')
            raise SystemExit(f'FAIL: {error}') from error


if __name__ == '__main__':
    main()
