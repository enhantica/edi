"""Run the crystallite freedom matrix through the production Qt experiment model."""

import json
import os
import subprocess
from pathlib import Path

import pytest

from tests.fixtures.shape_freedom.cif_readback import microstructure_loops
from tests.fixtures.shape_freedom.generate import CELLS, SHAPES, TERMS, fields, materialize
from tests.integration.app.test_e04_t1_projects import runner

QML = Path(__file__).with_name('tst_crystallite_shape_freedom.qml')
CASE = 'CrystalliteShapeFreedom::test_switch'


@pytest.mark.parametrize(
    ('setting', 'shape'), [(part, shape) for part in CELLS for shape in SHAPES]
)
def test_app_shape_edit_uses_only_independent_fixed_fields(tmp_path, setting, shape):
    materialize(tmp_path / 'starting-project', f'{setting}--ellipsoid--switch')
    (tmp_path / 'case.json').write_text(
        json.dumps({'shape': shape, 'allowed': fields(setting, shape), 'terms': sorted(TERMS)}),
        encoding='ascii',
    )
    result = subprocess.run(
        [
            str(runner()),
            '-input',
            str(QML),
            CASE,
            '-o',
            '-,txt',
        ],
        env={
            **os.environ,
            'EDI_ACCEPTANCE_REFERENCE': str(tmp_path),
            'QT_QPA_PLATFORM': 'offscreen',
            'QT_QUICK_BACKEND': 'software',
        },
        capture_output=True,
        encoding='utf-8',
        errors='replace',
        timeout=15,
        check=False,
    )
    output = result.stdout + result.stderr
    assert result.returncode == 0 and f'PASS   : edi_app::{CASE}()' in output, (
        'The production app must expose only the independent shape parameters: ' + output
    )
    allowed = fields(setting, shape)
    if allowed:
        tables = microstructure_loops(tmp_path / 'saved-project')
        assert tables.keys() == {'microstructure', 'microstructure_shape'}, (
            'App save writes the selected models and shape under their new category names.'
        )
        assert len(tables['microstructure']) == 1 and tables['microstructure'][0].keys() == {
            'structure_id',
            'size_model',
            'strain_model',
            'broad_gauss_strain',
            'broad_lorentz_strain',
        }, 'Only the current isotropic strain provides width columns after the app shape switch.'
        columns = {'structure_id', 'shape', *allowed}
        if setting == 'orthorhombic' and shape == 'cylinder':
            columns.add('shape_axis')
        assert (
            len(tables['microstructure_shape']) == 1
            and tables['microstructure_shape'][0].keys() == columns
        ), 'App save writes only the geometry used by this shape and Laue setting.'
