"""Cross-check the displayed stage Rwp against the saved single-bank pattern."""

import math
import re

import edi
import gemmi
import pytest

from tests.fixtures.assistant_sequence.determined_terms import BACKGROUND_A
from tests.fixtures.assistant_sequence.finish_rule_projects import finish_rule_project
from tests.fixtures.assistant_sequence.sequence_rule_projects import calculate


def saved_rwp(path):
    name = 'experiments/bank.edi'
    saved = {file.relative_to(path).as_posix(): file.read_bytes() for file in path.rglob('*.edi')}
    # The standalone SDK writes a calculated pattern from the saved fit parameters.
    # Integrate the measured and calculated intensities directly, with inverse
    # variance weights, without using either solver's agreement-factor record.
    curve = {x: float(value) for x, value in calculate(saved, name).items()}
    block = gemmi.cif.read_file(str(path / name)).sole_block()
    rows = [
        tuple(map(float, row))
        for row in block.find('_data.', ['two_theta', 'intensity_meas', 'intensity_meas_su'])
    ]
    numerator = math.fsum(((measured - curve[x]) / su) ** 2 for x, measured, su in rows)
    denominator = math.fsum((measured / su) ** 2 for _, measured, su in rows)
    return math.sqrt(numerator / denominator)


def test_the_adopted_background_stage_displays_rwp_next_to_chi_square(tmp_path):
    path = finish_rule_project(tmp_path, 'stage-rwp')
    project = edi.Project.load(path)
    report = project.fit_sequence(givens={'subset': [BACKGROUND_A]})
    assert report['status'] == 'completed' and report['n_free'] == 1, (
        'The one-direction witness must settle on the fitted background saved by its only stage'
    )
    project.save()
    expected = saved_rwp(path)
    rows = [line.strip(' |').split('|') for line in report['table'].splitlines() if '|' in line]
    stage_header = next(
        ([cell.strip() for cell in row] for row in rows if row[0].strip() == 'Stage'), []
    )
    chi = next(
        (
            i
            for i, cell in enumerate(stage_header)
            if 'χ' in cell or 'chi-square' in cell.casefold()
        ),
        -1,
    )
    rwp = next((i for i, cell in enumerate(stage_header) if 'rwp' in cell.casefold()), -1)
    assert chi >= 0 and rwp >= 0 and abs(chi - rwp) == 1, (
        'The fit report must put the stage Rwp column next to chi-square'
    )
    stage = next((row for row in rows if row[0].strip() == 'background'), [])
    cell = stage[rwp] if len(stage) > rwp else ''
    values = re.findall(r'(\d+(?:\.\d+)?)\s*(%?)', cell)
    assert values, 'The adopted background stage must show a numeric Rwp alongside its objective'
    number, suffix = values[-1]
    units = 100 if suffix or '%' in stage_header[rwp] else 1
    decimals = len(number.rpartition('.')[2]) if '.' in number else 0
    assert float(number) == pytest.approx(units * expected, abs=0.5 * 10**-decimals + 1e-5), (
        'The adopted stage Rwp must match the value calculated from the saved pattern '
        'to the displayed precision'
    )
