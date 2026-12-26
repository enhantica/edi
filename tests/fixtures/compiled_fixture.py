# SPDX-License-Identifier: BSD-3-Clause
"""The small compiled fixtures of the download tests, built once in a test run when needed."""

import atexit
import json
import os
import runpy
import shutil
import subprocess
import sys
import tempfile
from functools import cache
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# Named in full, so that the check for app builds in pull request tests follows these two alone.
BUILDERS = {
    'native_transport': 'tests/fixtures/native_transport/build.py',
    'extraction_reference': 'tests/fixtures/extraction_reference/build.py',
}


@cache
def built(name, *options):
    """The folder with the compiled files of the fixture `name`, which goes when the run ends."""
    folder = Path(tempfile.mkdtemp(prefix=f'edi-{name}-'))
    atexit.register(shutil.rmtree, folder, ignore_errors=True)
    tools = str(Path(sys.prefix) / 'bin')
    made = subprocess.run(
        [sys.executable, str(ROOT / BUILDERS[name]), str(folder), *options],
        capture_output=True,
        text=True,
        timeout=60,
        check=False,
        env={
            **os.environ,
            'PATH': os.pathsep.join([tools, os.environ.get('PATH', '')]),
            'CMAKE_GENERATOR': 'Ninja',
        },
    )
    assert made.returncode == 0, f'The {name} fixture builds: {made.stdout}{made.stderr}'
    return folder


def compiled_fixture(name, variable, *options):
    """The fixture in the folder that `variable` names, else the one this run builds."""
    given = os.environ.get(variable)
    folder = Path(given) if given else built(name, *options)
    receipt = json.loads((folder / 'sources.json').read_text(encoding='utf-8'))
    assert receipt == runpy.run_path(str(ROOT / BUILDERS[name]))['sources'](), (
        f'The compiled {name} fixture was made from the committed sources'
    )
    return folder


def recorded_transport():
    headers = Path(sys.prefix) / 'include'
    return compiled_fixture(
        'native_transport', 'EDI_TRANSPORT_FIXTURE_DIR', '--curl-headers', str(headers)
    )


def recorded_file_failures():
    return compiled_fixture('extraction_reference', 'EDI_FILE_FAILURE_FIXTURE_DIR')
