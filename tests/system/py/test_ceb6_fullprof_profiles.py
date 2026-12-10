"""Measured CeB6 fits against FullProf with matching peak-profile inputs."""

import hashlib
import json
import math
import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[2] / 'fixtures/magnetic_k_set/ceb6-profile'
REFERENCE = json.loads((ROOT / 'reference.json').read_text())
COORDINATES = (
    'structure.atom_site_moment[Ce1].crystalaxis_x',
    'structure.atom_site_moment[Ce2].crystalaxis_x',
)


@pytest.mark.parametrize('profile', ['npr5-only', 'npr5-asymmetry-off'])
def test_ceb6_measured_fit_agrees_with_its_fullprof_profile(tmp_path, profile):
    for name, digest in REFERENCE['edi_inputs'].items():
        assert hashlib.sha256((ROOT / name).read_bytes()).hexdigest() == digest, (
            'The native project inputs retain their independently transcribed bytes'
        )

    source = shutil.copytree(ROOT / 'project', tmp_path / 'project')
    (source / 'experiments').mkdir()
    shutil.copyfile(ROOT / f'{profile}.edi', source / 'experiments/d20.edi')
    result = edi.Project.load(source).analysis.fit()
    expected = REFERENCE['profiles'][profile]

    assert result.converged and result.iterations > 0, (
        'The measured fit must converge after varying both magnetic coordinates'
    )
    assert set(result.values) == set(COORDINATES), (
        'Only the two independent CeB6 moment coordinates enter the measured fit'
    )
    assert result.rwp == pytest.approx(expected['rwp'], rel=0.05, abs=0), (
        'The fitted weighted residual agrees with the matching FullProf profile'
    )
    rexp = result.rwp / math.sqrt(result.reduced_chi_square)
    assert rexp == pytest.approx(expected['rexp'], rel=0, abs=0.00005), (
        'The expected residual agrees at the two-decimal percent precision of the FullProf summary'
    )
    # Ce2 carries the negative of the second FullProf coefficient in this cell.
    actual = (result.values[COORDINATES[0]], -result.values[COORDINATES[1]])
    for value, reference, su in zip(
        actual, expected['coefficients'], expected['standard_uncertainties'], strict=True
    ):
        assert value == pytest.approx(reference, rel=0, abs=su), (
            'The measured fit recovers each FullProf coefficient within its printed uncertainty'
        )
