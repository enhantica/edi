"""Use the independently frozen roughness specimens from the linked crysta source."""

import csv
import io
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
import io
import json
import sys
from pathlib import Path

from tests.fixtures.surface_roughness.specimens import FIXTURE, write_fit

root, case, route, alternate = sys.argv[1:]
if case == 'signed':
    from tests.fixtures.surface_roughness.specimens import write_negative_project

    write_negative_project(Path(root), route=route)
    print('{}')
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


def check_pattern_handoff(path):
    lines = path.read_text().splitlines()
    annotations = [line for line in lines if line.startswith('#')]
    reader = csv.DictReader(
        io.StringIO('\n'.join(line for line in lines if not line.startswith('#')))
    )
    rows = list(reader)
    fields = reader.fieldnames or []
    assert rows, 'The exported pattern is readable as numeric CSV'
    assert {'two_theta', 'intensity_meas', 'intensity_meas_su'} <= set(fields), (
        'The ordinary CSV reader retains the established measured columns'
    )
    calculated = [name for name in fields if 'intensity_calc' in name]
    assert any('intensity_calc_nuclear[alpha]' in name for name in calculated), (
        'A qualified export still supplies the independently signed calculated component'
    )
    meanings = (
        Path(__file__).resolve().parents[3] / 'website/surfaces/docs/user-guide/data-formats.md'
    )
    section = meanings.read_text().split('## Saving a pattern or a structure', 1)[1]
    description = section.split('\n## ', 1)[0].lower()
    assert PHYSICAL_REASON.search(description), (
        'The documented pattern reader explains the physical qualification'
    )
    statuses = [
        name for name in fields if 'status' in name.lower() and name.lower() in description
    ]
    if statuses:
        for row in rows:
            assert any(PHYSICAL_REASON.search(row[name]) for name in statuses), (
                'Each numeric row that carries calculated data also carries its physical status'
            )
    else:
        marked = 'header' in description and all(
            PHYSICAL_REASON.search(name) for name in calculated
        )
        commented = 'comment' in description and any(
            PHYSICAL_REASON.search(line) for line in annotations
        )
        assert marked or commented, (
            'The documented CSV convention qualifies all calculated columns or the whole pattern'
        )
    (nuclear,) = [name for name in calculated if 'intensity_calc_nuclear[alpha]' in name]
    assert min(float(row[nuclear]) for row in rows if row[nuclear]) < 0, (
        'The documented numeric series retains the actual inverted contribution'
    )
    (total,) = [
        name
        for name in calculated
        if name == 'intensity_calc' or re.search(r'intensity_calc(?:$|[^_a-z])', name)
    ]
    assert min(float(row[total]) for row in rows if row[total]) > 0, (
        'The total stays positive and cannot serve as the physical signal'
    )


def check_refused_handoff(receipt, path):
    assert PHYSICAL_REASON.search(receipt), (
        'A refused export gives the physical reason to the caller: ' + receipt
    )
    assert not path.exists(), 'Refusing a physical result leaves no apparently usable export'


def check_structure_handoff(path):
    document = gemmi.cif.read_file(str(path))
    assert any(block.find_value('_cell.length_a') for block in document), (
        'The qualified structure-only export remains a readable structure CIF'
    )
    (status,) = [block for block in document if block.find_value('_edi_fit_result.exit_reason')]
    assert status.find_value('_edi_fit_result.exit_reason') == 'not_physical', (
        'The fitted structure travels with its nonphysical fit status'
    )
    assert status.find_value('_edi_fit_result.stopping_rule') == 'negative_surface_roughness', (
        'A CIF reader can identify why the retained structure is unqualified'
    )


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
