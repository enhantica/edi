"""Whole catalogue inputs and labelled regression pins; the README says when each was recorded."""

import json
import shutil
from pathlib import Path
from tempfile import TemporaryDirectory

from tests.fixtures.metadata_transition import microstructure_inputs
from tests.fixtures.metadata_transition.example_constraints import previous_content
from tests.fixtures.metadata_transition.schema_six_inputs import joined_ceria

ROOT = Path(__file__).resolve().parents[3]
INPUTS = json.loads((ROOT / 'tests/fixtures/e05_t1/cli.json').read_text())['cases']
BASELINE = Path(__file__).with_name('catalogue_regression.json')
CERIA = 'pd-xray-cwl_ceo2-round-robin'


def materialize(root, case):
    path = str(case['path'])
    source = path.replace('docs/user/cli/', 'tests/fixtures/projects/', 1)
    shutil.copytree(ROOT / source, root)
    for path in root.rglob('*.edi'):
        # The pins were captured before two LBCO examples held the B of La and Ba equal.
        path.write_bytes(previous_content(path.read_bytes()))
    if case['id'] == CERIA:
        separate_standard(root, path.replace('tests/fixtures/projects/', 'docs/user/cli/', 1))
    return root


def separate_standard(root, source):
    """The pin was captured when the standard was fitted alone, before the sample joined it."""
    for name, row in joined_ceria().items():
        path = root / Path(name).relative_to(source)
        path.write_bytes(microstructure_inputs.restore(path.read_bytes(), row))
    (root / 'experiments/sample.edi').unlink()
    (root / 'structures/broadened.edi').unlink()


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
