"""Whole catalogue inputs with only the captured historical descent made explicit."""

import json
import shutil
from pathlib import Path
from tempfile import TemporaryDirectory

from tests.fixtures.e05_t1.iteration_record import pin_declared_descent

ROOT = Path(__file__).resolve().parents[3]
CAPTURES = json.loads((ROOT / 'tests/fixtures/e05_t1/cli.json').read_text())['cases']


def materialize(root, case):
    shutil.copytree(ROOT / case['path'], root)
    pin_declared_descent(root / 'analysis/analysis.edi', case['record']['descent'])
    return root


def project_files(name):
    case = next((case for case in CAPTURES if case['id'] == name), None)
    if case is None:
        return {}
    with TemporaryDirectory() as scratch:
        source = materialize(Path(scratch) / name, case)
        return {
            path.relative_to(source).as_posix(): path.read_bytes()
            for path in source.rglob('*')
            if path.is_file()
        }
