"""Fit independently simulated lognormal cylinder patterns with the CW shape model."""

from math import pi
from pathlib import Path

import edi
import numpy as np
import pytest

from tools.testing.fit_policy import FitPolicyViolation, generated_project

FIXTURE = (
    Path(__file__).resolve().parents[2] / 'fixtures/sample_broadening/cylinder_series/generate.py'
)
GENERATOR = generated_project(FIXTURE)


def _write_project(root, documents):
    for relative, contents in documents.items():
        path = root / relative
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(contents)


def test_portlandite_cylinder_refuses_tau_above_voigt_domain(tmp_path):
    axis = 53 + np.arange(201) * 0.01
    signal = np.ones_like(axis)
    _write_project(tmp_path, GENERATOR['project_documents'](46.9, 9.6, 1.2, axis, signal))
    valid = edi.Project.load(tmp_path)
    valid.calculate()
    assert np.max(valid.experiments[0].data.intensity_calc) > 0, (
        'The same Portlandite model at admissible tau must calculate a nonzero (111) peak.'
    )

    _write_project(tmp_path, GENERATOR['project_documents'](46.9, 9.6, 1.625, axis, signal))
    with pytest.raises((RuntimeError, ValueError), match=r'tau 1\.6250* is outside \[1, 1\.468'):
        edi.Project.load(tmp_path).calculate()


@pytest.mark.parametrize('diameter', [10, 50])
@pytest.mark.parametrize('aspect_ratio', [0.25, 0.5, 1, 2, 4])
def test_cylinder_fit_recovers_area_and_volume_weighted_sizes(tmp_path, diameter, aspect_ratio):
    height = diameter * aspect_ratio
    root = tmp_path / f'd{diameter}-h{aspect_ratio}'
    _write_project(root, GENERATOR['project_files'](root.name))
    project = edi.Project.load(root)
    result = project.fit()
    assert result.converged and result.iterations > 0, (
        'The four free parameters must converge from the perturbed starting model.'
    )

    sizes = project.experiments[0].crystallite('portlandite')
    area_diameter = 4 / pi * sizes['crystallite_larea_1'][0]
    volume_diameter = 3 * pi / 8 * sizes['crystallite_lvol_1'][0]
    np.testing.assert_allclose(
        [area_diameter, sizes['crystallite_larea_3'][0]],
        [diameter, height],
        rtol=0.10,
        err_msg='Area-weighted cylinder diameter and height must be within 10% of the inputs.',
    )
    np.testing.assert_allclose(
        [volume_diameter, sizes['crystallite_lvol_3'][0]],
        [1.2 * diameter, 1.2 * height],
        rtol=0.10,
        err_msg='Volume-weighted cylinder diameter and height must be within 10% of the inputs.',
    )


def test_generated_cylinder_admission_refuses_changed_observations(tmp_path):
    root = tmp_path / 'd10-h1'
    documents = GENERATOR['project_files'](root.name)
    key = 'experiments/pattern.edi'
    header, row = documents[key].rsplit(b'\n', 2)[:2]
    angle, index, _, sigma = row.split()
    documents[key] = header + b'\n' + b' '.join((angle, index, b'2.0', sigma)) + b'\n'
    _write_project(root, documents)
    project = edi.Project.load(root)
    with pytest.raises(FitPolicyViolation, match='does not resolve to a corpus case'):
        project.fit()
