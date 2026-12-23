"""The sections of a powder experiment in the report: their order and their declared rows."""

import json
import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
# The order of an experiment's page. A section without rows is left out, and one that the
# input does not declare (its absorption, its scattering tables) is not compared.
ORDER = [
    'experiment_type',
    'data',
    'instrument',
    'peak_profile',
    'instrument_profile',
    'background',
    'linked_structure',
    'excluded_region',
    'preferred_orientation',
]
REGIONS = """
loop_
_excluded_region.id
_excluded_region.start
_excluded_region.end
low 10 39
high 73 90

_background.type"""


def numbers(section):
    return [[float(cell) for cell in row] for row in section['table']['rows']]


# A background row as the input declares it: position and intensity, or order and coefficient.
@pytest.mark.parametrize(
    ('background', 'rows'),
    [
        (
            'line-segment',
            [[10.011, 4], [10.019, 5], [24.873, 6], [25.111, 7], [30.87, 8], [72.321, 9]],
        ),
        ('polynomial', [[0, 4], [1, 1], [2, 2]]),
    ],
    ids=['line-segment', 'polynomial'],
)
def test_experiment_sections_keep_their_order_and_declared_rows(tmp_path, background, rows):
    source = tmp_path / 'project'
    shutil.copytree(ROOT / 'tests/fixtures/loop_parameter_ids' / background, source)
    file = source / 'experiments/bank.edi'
    text = file.read_text()
    assert text.count('\n_background.type') == 1, 'The regions go in at one known place'
    file.write_text(text.replace('\n_background.type', REGIONS))
    project = edi.Project.load(source)
    document = json.loads(project.report.model(excluded=['charts', 'reflections']).to_json())
    (experiment,) = document['experiments']
    sections = {section['id']: section for section in experiment['categories']}
    assert [name for name in sections if name in ORDER] == ORDER, (
        'Every declared section is in the report, in the order of the page'
    )
    kinds = [row['text'] for row in sections['experiment_type']['rows']]
    assert kinds == ['Powder', 'Constant wavelength', 'Neutron', 'Bragg'], (
        'The experiment type names the sample, the beam, the probe and the scattering'
    )
    summary = {row['label']: row['text'] for row in sections['data']['rows']}
    assert summary['Points'] == '9', 'The data section counts the nine points of the file'
    assert numbers(sections['background']) == rows, 'Each background row is as declared'
    ((structure, scale),) = sections['linked_structure']['table']['rows']
    assert (structure, float(scale)) == ('phase', 0.7), 'The linked structure has its scale'
    assert numbers(sections['excluded_region']) == [[10, 39], [73, 90]], (
        'Each excluded region has its start and end'
    )
    ((structure, *texture),) = sections['preferred_orientation']['table']['rows']
    assert (structure, [float(cell) for cell in texture]) == ('phase', [0.73, 0.2]), (
        'The texture row has its March coefficient and random fraction'
    )
