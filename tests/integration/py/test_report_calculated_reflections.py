"""The report lists the reflections of a pattern calculated over a range, without measured data.

Which reflections there are, with their d and 2θ, follows from the cubic cell, the wavelength and
the range in the project's files: 1/d² = (h² + k² + l²)/a² and Bragg's law. Their F² are those the
library gives.
"""

import json
from math import asin, degrees, sqrt
from pathlib import Path

import edi
import numpy as np
import pytest

ROOT = Path(__file__).resolve().parents[3]
SIMULATION = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco_simulation/project'
# From structures/lbco.edi (P m -3 m) and experiments/hrpt.edi.
LENGTH_A, WAVELENGTH, FROM, TO = 3.88, 1.494, 10, 160


def expected_reflections():
    """Each reflection of the primitive cubic cell in the range: d and 2θ by its h ≥ k ≥ l."""
    found = {}
    for h in range(1, 10):
        for k in range(h + 1):
            for l in range(k + 1):  # noqa: E741
                d = LENGTH_A / sqrt(h * h + k * k + l * l)
                if 2 * d >= WAVELENGTH and FROM <= 2 * degrees(asin(WAVELENGTH / (2 * d))) <= TO:
                    found[h, k, l] = (d, 2 * degrees(asin(WAVELENGTH / (2 * d))))
    return found


def test_report_lists_the_reflections_of_a_pattern_without_data():
    project = edi.Project.load(SIMULATION)
    project.calculate()
    document = json.loads(project.report.model().to_json())
    tables = [
        row['table'] for row in document['experiments'][0]['categories'] if row['id'] == 'refln'
    ]
    assert len(tables) == 1, 'The report has one table of reflections for the simulated pattern'
    rows = tables[0]['rows']
    # Structure, d, sinθ/λ, h, k, l, F, F², 2θ.
    shown = {
        tuple(sorted((abs(int(index)) for index in row[3:6]), reverse=True)): row for row in rows
    }
    expected = expected_reflections()
    assert len(expected) == 28, 'The cell, the wavelength and the range give 28 reflections'
    assert len(rows) == len(shown), 'The report lists no reflection twice'
    assert shown.keys() == expected.keys(), 'The report lists every reflection in the range'
    refln = project.experiment.refln
    indices = np.stack([refln.index_h, refln.index_k, refln.index_l], axis=1)
    library = {
        tuple(sorted(map(abs, hkl), reverse=True)): f_squared
        for hkl, f_squared in zip(indices.tolist(), refln.f_squared_calc, strict=True)
    }
    for hkl, (d, two_theta) in expected.items():
        row = shown[hkl]
        assert float(row[1]) == pytest.approx(d, abs=1e-4), f'd of {hkl} follows from the cell'
        assert float(row[8]) == pytest.approx(two_theta, abs=1e-2), f"2θ of {hkl} is Bragg's"
        assert float(row[7]) == pytest.approx(library[hkl], abs=5.1e-4), (
            f'F² of {hkl} is the library value'
        )
