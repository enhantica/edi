"""Use the independently frozen roughness specimens from the linked crysta source."""

import json
import os
import subprocess
import sys

import gemmi

from conftest import crysta_reference_source

STAGE = """
import json
import sys
from pathlib import Path

from tests.fixtures.surface_roughness.specimens import FIXTURE, write_fit

root, case, route, alternate = sys.argv[1:]
reference = json.loads((FIXTURE / 'fit_reference.json').read_text())[case]
write_fit(Path(root), case, reference, route=route, alternate=alternate == 'True')
print(json.dumps(reference))
"""


def specimen(root, case, *, route='single', alternate=False):
    source = crysta_reference_source()
    assert (source / 'tests/fixtures/surface_roughness/fit_reference.json').is_file(), (
        'The linked crysta source must carry the independently frozen powder specimens'
    )
    run = subprocess.run(
        [sys.executable, '-c', STAGE, str(root), case, route, str(alternate)],
        cwd=source,
        env={**os.environ, 'OPENBLAS_NUM_THREADS': '1', 'OMP_NUM_THREADS': '1'},
        text=True,
        capture_output=True,
        check=False,
        timeout=20,
    )
    assert run.returncode == 0, 'The independent powder authoring script succeeds: ' + run.stderr
    return json.loads(run.stdout)


def coefficient(project, name='bank', *, letter='a'):
    experiment = project.experiments[name]
    return getattr(experiment.surface_roughness, f'{experiment.surface_roughness_type}_{letter}')


def file_coefficient(root):

    block = gemmi.cif.read_file(str(root / 'experiments/bank.edi')).sole_block()
    return gemmi.cif.as_number(block.find_value('_surface_roughness.pitschke_a'))
