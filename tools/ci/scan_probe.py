# SPDX-License-Identifier: BSD-3-Clause
"""Build the scan tests' observer of the app once a run and hand it to the system parts.

    python tools/ci/scan_probe.py build   # one CI job, in the app environment
    python tools/ci/scan_probe.py ready   # each system part, before its tests

The observer (tests/fixtures/scan_app/build_probe.py) is an app of its own, which takes longer to
build than a test's setup may. Its receipt names crysta's source files and its Python package holds
some of them, and no stored file may (ADR-0083). So `build` keeps the programs, and the receipt
without those lists but with their digest. `ready` makes the lists again from the part's own SDK
and source, and writes the full receipt only when the digest agrees. The tests then check the
receipt as they check one of their own build.
"""

import hashlib
import json
import os
import shutil
import subprocess
import sys
import tarfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT))

from tests.fixtures.scan_app.build_probe import fingerprint_headers, sdk_inputs  # noqa: E402

PROBE = ROOT / 'build/scan-probe'
KEPT = ROOT / 'build/scan-probe-kept'
SDK = ROOT / 'build/crysta-prefix'
SOURCE = ROOT / 'build/crysta-src'
PREFIX = 'scan-probe:'


def crysta_lists(sdk: Path, source: Path) -> dict:
    """What the receipt says of the SDK and of crysta's source, as build_probe.py writes it."""
    return {
        'sdk': sdk_inputs(sdk, source),
        'sdk_headers': fingerprint_headers(sdk / 'include'),
        'reference_source': {
            str(path.relative_to(source)): hashlib.sha256(path.read_bytes()).hexdigest()
            for path in sorted((source / 'src/bindings').rglob('*'))
            if path.is_file()
        },
    }


def digest(lists: dict) -> str:
    return hashlib.sha256(json.dumps(lists, sort_keys=True).encode()).hexdigest()


def slim(receipt: dict) -> dict:
    """The receipt without crysta's file lists, and their digest instead."""
    inputs = dict(receipt['compiled_inputs'])
    lists = {
        'sdk': inputs.pop('sdk'),
        'sdk_headers': receipt['sdk_headers'],
        'reference_source': receipt['reference_source'],
    }
    kept = {name: value for name, value in receipt.items() if name not in lists}
    return kept | {'compiled_inputs': inputs, 'crysta_lists': digest(lists)}


def whole(kept: dict, lists: dict) -> dict:
    """The receipt as it was built, or a refusal when this machine's crysta is another one."""
    receipt = dict(kept)
    if receipt.pop('crysta_lists') != digest(lists):
        raise SystemExit(f"{PREFIX} this job's crysta is not the one the observer was built with")
    own = dict(lists)
    receipt['compiled_inputs'] = {**receipt['compiled_inputs'], 'sdk': own.pop('sdk')}
    return receipt | own


def programs(receipt: dict) -> list[Path]:
    """The built files the receipt checks: observer, CLI, fault library and Python binding."""
    package = Path(receipt['reference_package'])
    return [
        Path(receipt['executable']),
        Path(receipt['cli']['path']),
        Path(receipt['io_fault_library']['path']),
        *(package / 'crysta' / name for name in receipt['reference_binary']),
    ]


def pack(probe: Path = PROBE, kept: Path = KEPT) -> None:
    receipt = json.loads((probe / 'receipt.json').read_text(encoding='utf-8'))
    shutil.rmtree(kept, ignore_errors=True)
    kept.mkdir(parents=True)
    # A tar, because an artifact forgets which files are programs.
    with tarfile.open(kept / 'programs.tar', 'w') as archive:
        for path in programs(receipt):
            archive.add(path, arcname=path.relative_to(probe).as_posix())
    (kept / 'receipt.json').write_text(
        json.dumps(slim(receipt), indent=2) + '\n', encoding='utf-8'
    )


def restore(
    probe: Path = PROBE, kept: Path = KEPT, sdk: Path = SDK, source: Path = SOURCE
) -> None:
    receipt = whole(
        json.loads((kept / 'receipt.json').read_text(encoding='utf-8')), crysta_lists(sdk, source)
    )
    probe.mkdir(parents=True, exist_ok=True)
    with tarfile.open(kept / 'programs.tar') as archive:
        archive.extractall(probe, filter='data')
    # The Python half of the binding's package, which the build copies from the same source.
    shutil.copytree(
        source / 'lib/crysta', Path(receipt['reference_package']) / 'crysta', dirs_exist_ok=True
    )
    (probe / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')


def build() -> None:
    command = [sys.executable, 'tests/fixtures/scan_app/build_probe.py', '--root', str(ROOT)]
    command += ['--build', str(PROBE), '--sdk', str(SDK), '--engine-source', str(SOURCE)]
    subprocess.run(command, cwd=ROOT, check=True)
    pack()
    size = (KEPT / 'programs.tar').stat().st_size / 1e6
    print(f'{PREFIX} built and kept, {size:.0f} MB')


def ready() -> None:
    if not (KEPT / 'receipt.json').is_file():
        # The tests that need it then fail on the missing receipt; a part never builds an app.
        print(f'{PREFIX} this run kept no observer')
        return
    restore()
    print(f'{PREFIX} the observer is in place')


if __name__ == '__main__':
    commands = {'build': build, 'ready': ready}
    if len(sys.argv) != 2 or sys.argv[1] not in commands:
        raise SystemExit('usage: scan_probe.py build|ready')
    os.chdir(ROOT)
    commands[sys.argv[1]]()
