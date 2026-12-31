"""The plain-data host, linked to the app the run has already built.

The host adds one program to the app's own library and changes no product source, so it needs no
second app build:

    python -m tests.fixtures.plain_data.host --native build/app --output FOLDER

`binary` gives the tests that host when it is there, or builds one of its own (build_probe.py).
"""

import argparse
import hashlib
import json
import os
import re
import shlex
import shutil
import subprocess
from pathlib import Path

from tests.fixtures.scan_app.build_probe import fingerprint

ROOT = Path(__file__).resolve().parents[3]
SOURCE = Path(__file__).with_name('probe.cpp')
RECEIPT = ROOT / 'build/tutorial-transactions/plain-data/receipt.json'
MODULE_OBJECT = 'app/CMakeFiles/edi_app_module.dir/src/session.cpp.o'
RUNNER_OBJECTS = 'app/CMakeFiles/edi_app_tests.dir/'


def digest(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def last_command(native: Path, target: str) -> list[str]:
    """The command Ninja runs for this target of the finished app build."""
    said = subprocess.check_output(
        ['ninja', '-C', str(native), '-t', 'commands', target], text=True
    )
    command = shlex.split(said.splitlines()[-1])
    return command[2:-2] if command[:2] == [':', '&&'] and command[-2:] == ['&&', ':'] else command


def link(root: Path, native: Path, output: Path) -> dict:
    """Compile the host's one source as the app's own are, and link it for the test runner."""
    root, native, output = root.resolve(), native.resolve(), output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    production = fingerprint(root)
    compiled = last_command(native, MODULE_OBJECT)
    for flag in ('-o', '-c', '-MF', '-MT'):
        if flag in compiled:
            at = compiled.index(flag)
            del compiled[at : at + 2]
    host, probe = output / 'plain_data_probe', output / 'probe.o'
    subprocess.run(
        [*(arg for arg in compiled if arg != '-MD'), '-o', str(probe), '-c', str(SOURCE)],
        cwd=native,
        check=True,
    )
    linked = [
        arg
        for arg in last_command(native, 'edi_app_tests')
        if not arg.startswith('-Wl,--dependency-file=')
        and not (
            arg.startswith(RUNNER_OBJECTS) and not arg.endswith('/edi_app_build_commit.cpp.o')
        )
    ]
    linked[linked.index('-o') + 1] = str(host)
    library = next(arg for arg in linked if arg.endswith('/libedi_app_module.a'))
    linked.insert(linked.index(library), str(probe))
    subprocess.run(linked, cwd=native, check=True)
    sdk = re.search(
        r'^crysta_DIR:[^=]*=(.+)/lib/cmake/crysta$',
        (native / 'CMakeCache.txt').read_text(encoding='utf-8'),
        re.MULTILINE,
    )
    if fingerprint(root) != production or sdk is None:
        raise RuntimeError('The plain-data host needs the unchanged sources and SDK of the app')
    receipt = {
        'production': production,
        'source': digest(SOURCE),
        'engine': (Path(sdk[1]) / '.crysta-sha').read_text(encoding='utf-8').strip(),
        'binary': str(host),
        'binary_sha256': digest(host),
    }
    (output / 'receipt.json').write_text(json.dumps(receipt, indent=2) + '\n', encoding='utf-8')
    return receipt


def prepared(sdk: Path) -> Path | None:
    """The run's host if it has one, refused unless it is of the sources and engine under test."""
    own = {'EDI_PLAIN_DATA_HOST_BUILD', 'EDI_PLAIN_DATA_SDK_DIR', 'EDI_PLAIN_DATA_SOURCE_ROOT'}
    if not RECEIPT.is_file() or own & set(os.environ):
        return None
    receipt = json.loads(RECEIPT.read_text(encoding='utf-8'))
    host = Path(receipt['binary'])
    found = {
        'production': fingerprint(ROOT),
        'source': digest(SOURCE),
        'engine': (sdk / '.crysta-sha').read_text(encoding='utf-8').strip(),
        'binary_sha256': digest(host),
    }
    differing = [name for name, value in found.items() if receipt[name] != value]
    if differing:
        raise RuntimeError(f'The prepared plain-data host is of another state: {differing}')
    return host


def binary(sdk: Path, build: Path, source: Path = ROOT) -> Path:
    """The run's host, or one built here when the run has none or a test names its own build."""
    if host := prepared(sdk):
        return host
    pixi = shutil.which('pixi') or 'pixi'
    builder = str(Path(__file__).with_name('build_probe.py'))
    command = [pixi, 'run', '-e', 'app', 'python', builder]
    command += ['--root', str(source), '--build', str(build), '--sdk', str(sdk)]
    if gui := os.environ.get('EDI_SCAN_APP_GUI_SOURCE'):
        command += ['--gui-source', gui]
    subprocess.run(command, check=True)
    return build / 'cmake/tests/fixtures/plain_data/plain_data_probe'


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument('--native', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    args = parser.parse_args()
    print(link(ROOT, args.native, args.output)['binary'])
