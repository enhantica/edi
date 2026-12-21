"""Whole catalogue inputs and explicitly labelled pre-change regression pins."""

import json
import shutil
from pathlib import Path
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[3]
INPUTS = json.loads((ROOT / 'tests/fixtures/e05_t1/cli.json').read_text())['cases']
BASELINE = Path(__file__).with_name('catalogue_regression.json')


def materialize(root, case):
    shutil.copytree(ROOT / case['path'], root)
    return root


def project_files(name):
    case = next((case for case in INPUTS if case['id'] == name), None)
    if case is None:
        return {}
    with TemporaryDirectory() as scratch:
        source = materialize(Path(scratch) / name, case)
        return {
            path.relative_to(source).as_posix(): path.read_bytes()
            for path in source.rglob('*')
            if path.is_file()
        }
