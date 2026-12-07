"""Every public entrance admits the same integer reciprocal-lattice directions."""

import gzip
import pickle  # noqa: S403 - trusted committed GSAS-II fixture
from io import BytesIO
from pathlib import Path

import edi
import numpy as np
import pytest

from tests.fixtures.model_switch.generate import materialize
from tests.fixtures.shape_freedom.generate import cif_loop

ROOT = Path(__file__).resolve().parents[2] / 'fixtures' / 'sample_broadening'
BAD_AXIS = (ValueError, TypeError, RuntimeError, edi.IoError)
DIRECTION = {
    'zero': ((0, 0, 1), 'size_index_l', (0, 0, 0)),
    'oversized': ((0, 0, 1), 'size_index_h', (1001, 0, 1)),
    'fractional': ((0, 0, 1), 'size_index_h', (0.5, 0, 1)),
    'broken-orbit': ((1, 0, 1), 'size_index_k', (1, 1, 1)),
    'nonprincipal': ((0, 0, 1), 'size_index_h', (1, 0, 1)),
    'equivalent': ((0, 0, 1), 'size_index_l', (0, 0, 1001)),
}
ENTRANCES = ('live', 'file', 'gsas', 'fullprof')


def _native(root, axis):
    target = materialize(root, 'cw--monoclinic-b--1--size--uniaxial')
    path = target / 'experiments/pattern.edi'
    row = dict(
        zip(('size_index_h', 'size_index_k', 'size_index_l'), (str(i) for i in axis), strict=True)
    )
    row.update(structure_id='phase', size_model='uniaxial', size_axial_form='spheroid')
    sizes = [
        {'structure_id': 'phase', 'basis_label': label, 'value': value}
        for label, value in (('D_perp', '0.043'), ('D_par', '0.017'))
    ]
    path.write_text(
        path.read_text()
        + cif_loop('microstructure', [row])
        + cif_loop('microstructure_size_coefficient', sizes)
    )
    return target


def _gsas(root, axis):
    fixture = ROOT / 'gsas' / 'cw-uniaxial-isotropic-0.5.gpx.gz'
    source = BytesIO(gzip.decompress(fixture.read_bytes()))
    path = root / 'axis.gpx'
    with path.open('wb') as target:
        found = False
        while source.tell() < len(source.getbuffer()):
            block = pickle.load(source)  # noqa: S301 - committed GPX from the pinned generator
            if block[0][0] == 'Phases':
                for _, phase in block[1:]:
                    for histogram in phase['Histograms'].values():
                        histogram['Size'][3] = list(axis)
                        found = True
            pickle.dump(block, target, protocol=1)
    assert found, 'The axis fixture must change the declared GSAS-II size direction.'
    return path


def _fullprof(root, axis):
    source = ROOT / 'fullprof/platelet/platelet.pcr'
    control = source.read_text().replace('P n m a', 'P 1 2/m 1')
    marker = '0.0000 0.0000 1.0000   Platelet-Needle vector (Size)'
    assert control.count(marker) == 1, 'The source deck carries one visible platelet axis.'
    replacement = ' '.join(map(str, axis)) + '   Platelet-Needle vector (Size)'
    path = root / source.name
    path.write_text(control.replace(marker, replacement))
    measured = (
        ROOT.parents[2] / 'knowledge/verification/fullprof/pd-neut-cwl_pbso4_basic/pbso4.dat'
    )
    (root / measured.name).write_bytes(measured.read_bytes())
    return path


SOURCES = {'file': _native, 'gsas': _gsas, 'fullprof': _fullprof}


def _row(project):
    experiment = project.experiments[0]
    return experiment.microstructure[experiment.linked_structures[0].structure_id]


def _axis(project):
    row = _row(project)
    return row.size_index_h, row.size_index_k, row.size_index_l


def _start(root, entrance, case):
    start, edited, axis = DIRECTION[case]
    root.mkdir()
    if entrance == 'live':
        project = edi.Project.load(_native(root, start))
        index = ('size_index_h', 'size_index_k', 'size_index_l').index(edited)
        setattr(_row(project), edited, axis[index])
        return project
    return edi.Project.load(SOURCES[entrance](root, axis))


def _assert_reason(reason):
    message = str(reason).lower()
    assert any(
        field in message
        for field in ('axis', 'expected an integer', 'incompatible function arguments')
    ), f'An axis refusal identifies the input or its integer argument: {reason}'


@pytest.mark.parametrize('entrance', ENTRANCES)
@pytest.mark.parametrize('case', ['zero', 'oversized', 'fractional', 'broken-orbit'])
def test_uniaxial_entrances_refuse_invalid_axes_before_use(tmp_path, entrance, case):
    if entrance == 'live':
        initial, edited, invalid = DIRECTION[case]
        project = edi.Project.load(_native(tmp_path / 'initial', initial))
        index = ('size_index_h', 'size_index_k', 'size_index_l').index(edited)
        with pytest.raises(BAD_AXIS) as refused:
            setattr(_row(project), edited, invalid[index])
        assert _axis(project) == initial, 'A refused live edit preserves the previous axis.'
    else:
        with pytest.raises(BAD_AXIS) as refused:
            _start(tmp_path / entrance, entrance, case)
    _assert_reason(refused.value)


@pytest.mark.parametrize('entrance', ENTRANCES)
def test_uniaxial_entrances_preserve_valid_nonprincipal_axis(tmp_path, entrance):
    project = _start(tmp_path / entrance, entrance, 'nonprincipal')
    assert _axis(project) == (1, 0, 1), (
        'Monoclinic b permits a direction in the reciprocal ac plane.'
    )
    saved = tmp_path / 'saved'
    project.save_as(saved)
    reopened = edi.Project.load(saved)
    assert _axis(reopened) == (1, 0, 1), 'A valid nonprincipal direction survives save and reopen.'
    reopened.calculate()
    data = reopened.experiments[0].data
    x = np.asarray(data.axis())
    y = np.asarray(data.intensity_calc)
    if entrance == 'fullprof':
        # The FullProf control declares this evaluation range independently.
        y = y[(x > 10.0) & (x < 155.45)]
    assert y.size > 100 and np.isfinite(y).all() and y.max() > 0, (
        'An admitted axis reaches a finite physical calculation after reload.'
    )


def test_oversized_equivalent_axis_has_one_admission_policy(tmp_path):
    outcomes = {}
    for entrance in ENTRANCES:
        try:
            project = _start(tmp_path / entrance, entrance, 'equivalent')
        except BAD_AXIS as refused:
            _assert_reason(refused)
            outcomes[entrance] = 'refused'
            continue
        outcomes[entrance] = _axis(project)
    assert set(outcomes.values()) in ({'refused'}, {(0, 0, 1)}), (
        'The entrances must agree on refusal or exact reduction of the oversized direction: '
        + repr(outcomes)
    )
