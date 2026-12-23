"""Use the independently frozen roughness specimens from the linked crysta source."""

import csv
import json
import os
import re
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

import gemmi

from tests.conftest import crysta_reference_source

STAGE = """
import csv
import json
import sys
from pathlib import Path

from tests.fixtures.surface_roughness.specimens import FIXTURE, write_fit

root, case, route, alternate = sys.argv[1:]
if case == 'signed':
    from tests.fixtures.surface_roughness.specimens import write_negative_project

    write_negative_project(Path(root), route=route)
    print('{}')
elif case in {'rounding-sign', 'rounding-second-line', 'rounding-hides-line'}:
    from tests.fixtures.surface_roughness.specimens import write_rounding_crossing

    witness = write_rounding_crossing(
        Path(root), second_line=case == 'rounding-second-line',
        hides_line=case == 'rounding-hides-line', mode=route,
    )
    print(json.dumps(witness))
elif case in {'legacy-factors', 'parametric-factors'}:
    from tests.fixtures.surface_roughness.specimens import (
        stage_legacy_scan_factors, stage_parametric_roughness_series, write_mixed_outcome_scan,
    )

    if case == 'parametric-factors':
        held = stage_parametric_roughness_series(Path(root))
    else:
        write_mixed_outcome_scan(Path(root), route=route, signed_point=1)
        held = stage_legacy_scan_factors(Path(root))
    print(json.dumps(held))
elif case == 'mixed-outcome':
    from tests.fixtures.surface_roughness.specimens import write_mixed_outcome_scan

    write_mixed_outcome_scan(Path(root), route=route, signed_point=int(alternate))
    print('{}')
else:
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


FIT_SPECIMENS = {
    'overlap-single': ('overlap', 'single', True),
    'overlap-joint': ('overlap', 'joint', True),
    'switch-pitschke': ('pitschke', 'single', False),
    'switch-suortti': ('suortti', 'single', False),
    'switch-smooth_free': ('smooth_free', 'single', False),
    'smooth': ('smooth', 'single', False),
    'signed': ('signed', 'single', False),
    'signed-scan': ('signed', 'sequential', False),
}


def project_files(name):
    """Regenerate the exact reference bytes for the fit admission registry."""
    recipe = FIT_SPECIMENS.get(name)
    if recipe is None:
        return {}
    case, route, alternate = recipe
    with TemporaryDirectory(prefix='roughness-fit-reference-') as scratch:
        root = Path(scratch) / name
        specimen(root, case, route=route, alternate=alternate)
        return {
            path.relative_to(root).as_posix(): path.read_bytes()
            for path in root.rglob('*')
            if path.is_file()
        }


def coefficient(project, name='bank', *, letter='a'):
    experiment = project.experiments[name]
    return getattr(experiment.surface_roughness, f'{experiment.surface_roughness_type}_{letter}')


def file_coefficient(root):

    block = gemmi.cif.read_file(str(root / 'experiments/bank.edi')).sole_block()
    return gemmi.cif.as_number(block.find_value('_surface_roughness.pitschke_a'))


def standalone_command():
    root = Path(__file__).resolve().parents[3]
    candidates = [
        os.environ.get('EDI_CLI_EXECUTABLE'),
        root / 'build/ci-consumer/cli/easydiffraction',
        root / 'build/ci/cli/easydiffraction',
    ]
    binary = next((str(path) for path in candidates if path and Path(path).is_file()), None)
    assert binary is not None, 'The signed fit must reach the built standalone easydiffraction'
    return [binary]


PHYSICAL_REASON = re.compile(
    r'not[ _-]?physical|non[ _-]?physical|negative[ _-]+(?:surface[ _-]+)?roughness|'
    r'roughness.{0,50}negative',
    re.IGNORECASE,
)


def check_refused_handoff(receipt, path):
    assert PHYSICAL_REASON.search(receipt), (
        'A refused export gives the physical reason to the caller: ' + receipt
    )
    assert not path.exists(), 'Refusing a physical result leaves no apparently usable export'


def remove_result_point(root, early):
    for name in ('results.csv', 'results_experiments.csv', 'results-provenance.csv'):
        path = root / 'analysis' / name
        if not path.is_file():
            continue
        with path.open(newline='') as stream:
            header, *rows = csv.reader(stream)
        with path.open('w', newline='') as stream:
            csv.writer(stream, lineterminator='\n').writerows([
                header,
                *(row for row in rows if row and row[0] != early),
            ])
