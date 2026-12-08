"""The exact signed-group and commensurate admission rule at native boundaries."""

import re

import edi as api
import gemmi
import numpy as np
import pytest

from tests.fixtures.magnetic_pnma import commensurate as cases
from tests.fixtures.magnetic_pnma import reference as ref


@pytest.mark.parametrize('route', ['project', 'factory'])
@pytest.mark.parametrize('case', sorted(cases.INVALID))
def test_invalid_signed_groups_and_characters_refuse(tmp_path, route, case):
    text = cases.structure(**cases.INVALID[case])
    reader = (
        (lambda: api.Project.load(ref.project(tmp_path / 'input', text)))
        if route == 'project'
        else (lambda: api.StructureFactory.from_cif_str(text))
    )
    with pytest.raises(
        (ValueError, RuntimeError),
        match=r'(?i)magnetic|propagation|translation|centring|centering|duplicate|metric|identity|closed|theta',
    ):
        reader()


@pytest.mark.parametrize('route', ['project', 'factory'])
@pytest.mark.parametrize('case', sorted(cases.VALID))
def test_commensurate_and_strained_models_are_admitted(tmp_path, route, case):
    text = cases.structure(**cases.VALID[case])
    if route == 'project':
        model = api.Project.load(ref.project(tmp_path / 'input', text))
        structure = model.structure
        model.save_as(tmp_path / 'saved')
        saved = ref.columns((tmp_path / 'saved/structures/cosio.edi').read_text())
        assert '_parent_propagation_vector.kxkykz' in saved, (
            'Accepted propagation rows must survive the native save boundary'
        )
    else:
        structure = api.StructureFactory.from_cif_str(text)
    assert hasattr(structure, 'atom_site_moment'), (
        'Admission must retain magnetic content rather than silently discard it'
    )


def test_grey_centred_structure_has_zero_moments_and_undoubled_nuclear_intensity(tmp_path):
    # Both time signs fix moments at zero; each nuclear image counts once.
    source = cases.structure(
        period=2, operations=('x,y,z,+1', 'x,y,z,-1'), centrings=('x,y,z,+1', 'x+1/2,y,z,+1')
    )
    model = api.Project.load(ref.project(tmp_path / 'input', source))
    model.analysis.calculate()
    moment = model.structure.atom_site_moment['A']
    assert all(getattr(moment, 'crystalaxis_' + axis).value == 0 for axis in 'xyz'), (
        'The grey-group identity with negative time sign fixes every moment to zero'
    )
    before = np.asarray(model.experiment.refln.f_squared_calc).copy()
    assert np.all(np.asarray(model.experiment.refln.f_m_perp_squared_calc) == 0), (
        'Grey groups scatter no magnetic intensity'
    )
    model.save_as(tmp_path / 'saved')
    restored = api.Project.load(tmp_path / 'saved')
    restored.analysis.calculate()
    assert np.array_equal(before, restored.experiment.refln.f_squared_calc), (
        'Saving a grey group cannot multiply its nuclear scattering'
    )
    refl = restored.experiment.refln
    for h, k, index_l, f2 in zip(
        refl.index_h, refl.index_k, refl.index_l, refl.f_squared_calc, strict=True
    ):
        s2 = ((h / 8) ** 2 + (k / 5) ** 2 + (index_l / 6) ** 2) / 4
        expected = (2 * 2.49 * np.exp(-0.17 * s2)) ** 2 / 100 if h % 2 == 0 else 0
        assert f2 == pytest.approx(expected, rel=1e-11, abs=1e-12), (
            'Grey centred nuclear factors equal the independent two-site interference sum'
        )


def test_dead_detector_cell_is_excluded_on_the_products_own_grid(tmp_path):
    model = api.Project.load(ref.project(tmp_path / 'input'))
    model.analysis.calculate()
    grid = np.asarray(model.experiment.data.two_theta)
    status = list(model.experiment.data.calc_status)
    for angle, wanted in [(64.5953, 'incl'), (64.6953, 'excl'), (64.7953, 'incl')]:
        indices = np.flatnonzero(np.abs(grid - angle) < 1e-5)
        assert len(indices) == 1, (
            'Each dead-cell control must exist on this engines own point list'
        )
        assert str(status[int(indices[0])]) == wanted, (
            'Only the dead detector point is excluded; both immediate neighbours remain included'
        )


def iso_parent_variants(tmp_path, source):
    original = gemmi.cif.read_string(source).sole_block()
    signed = original.find_values('_space_group_symop_magn_operation.xyz')
    spatial = [gemmi.cif.as_string(value).rsplit(',', 1)[0] for value in signed]
    parent_item = '_space_group_magn.number_BNS "62.441"'
    problems = []
    for label, declaration in (
        ('symbol', "_space_group.name_H-M_alt 'P n m a'"),
        ('number', '_space_group.IT_number 62'),
        ('operators', 'loop_\n_space_group_symop.operation_xyz\n' + '\n'.join(spatial)),
    ):
        for with_bns in (False, True):
            route = f'{label}-{with_bns}'
            replacement = parent_item + '\n' + declaration if with_bns else declaration
            try:
                model = api.Project.load(
                    ref.project(tmp_path / route, source.replace(parent_item, replacement))
                )
            except (OSError, RuntimeError, ValueError) as error:
                problems.append((route, str(error)))
                continue
            for stage in ('save', 'resave'):
                target = tmp_path / f'{route}-{stage}'
                model.save_as(target)
                written = gemmi.cif.read_file(str(target / 'structures/cosio.edi')).sole_block()
                number = written.find_value('_parent_space_group.IT_number')
                name = written.find_value('_parent_space_group.name_H-M_alt')
                if number != '62' and (not name or gemmi.cif.as_string(name) != 'P n m a'):
                    problems.append((route, stage, 'Pnma parent absent'))
                if list(written.find_values('_iso_magneticmode_ID')) != ['1', '2', '3', '4']:
                    problems.append((route, stage, 'four published modes absent'))
                model = api.Project.load(target)
    assert not problems, (
        f'Every CoSiO child declaration retains the ISO parent and modes: {problems}'
    )


@pytest.mark.parametrize('name', ['isodistort.mcif', 'cosio1.mcif'])
def test_named_magnetic_cif_imports_preserve_moments_and_iso_loops(tmp_path, name):
    source_text = (ref.ROOT / 'cosio' / name).read_text()
    # The experiment names cosio; only the CIF block identifier needs that name.
    text, count = re.subn(r'(?m)^data_(?:isodistort-output)?$', 'data_cosio', source_text, count=1)
    assert count == 1, 'The fixture supplies exactly the structural block being named cosio'
    if name == 'isodistort.mcif':
        iso_parent_variants(tmp_path, text)
    root = ref.project(tmp_path / 'input')
    (root / 'structures/cosio.edi').write_text(text)
    model = api.Project.load(root)
    assert len(model.structure.atom_site_moment) == 2, (
        'Each independently supplied cobalt magCIF imports both magnetic sites'
    )
    model.save_as(tmp_path / 'saved')
    original = ref.columns(source_text)
    missing = {
        item.pair[0].lower()
        for block in gemmi.cif.read_string(source_text)
        for item in block
        if item.pair and item.pair[1] in {'?', '.'}
    }
    saved = ref.columns((tmp_path / 'saved/structures/cosio.edi').read_text())
    for key, values in original.items():
        if key.startswith('_iso_'):
            assert saved.get(key) == values, (
                'Every imported ISODISTORT token survives the native save'
            )

    # P3d's taken declarations must survive, even when the importer can count the sites.
    for key, values in original.items():
        if (
            key.startswith((
                '_space_group_magn.',
                '_space_group_magn_transforms.',
                '_space_group_symop_magn_operation.',
                '_space_group_symop_magn_centering.',
            ))
            and key not in missing
        ):
            assert saved.get(key) == values, (
                'Every supplied magnetic group descriptor and signed operator is retained'
            )
    factory = api.StructureFactory.from_cif_str(source_text)
    for index, label in enumerate(original['_atom_site_moment.label']):
        assert factory.atom_site_moment[label].symmform.replace(' ', '') == (
            'Mx,My,Mz' if index == 0 else '0,My,0'
        ), 'The magCIF factory derives the independently known Pnma axial subspaces'
    restored = api.Project.load(tmp_path / 'saved')
    restored.save_as(tmp_path / 'saved-again')
    again = ref.columns((tmp_path / 'saved-again/structures/cosio.edi').read_text())
    for key, values in saved.items():
        if key.startswith(('_iso_', '_space_group_magn', '_atom_site_moment.')):
            assert again.get(key) == values, (
                'A second load and save keeps imported magnetic declarations and opaque iso data'
            )


def test_invalid_cell_edit_is_atomic_and_loading_rederives_moment_ties(tmp_path):
    # R=(x+y,-y,z), gamma=60 degrees, a=b: invariance of axial M requires Mx=-My/2.
    source = cases.structure(
        b=4, gamma=60, operations=('x,y,z,+1', 'x+y,-y,z,+1'), moment='-.5 1 0'
    )
    # This parent is derived from the operator-defined structure, not a declared P1 subgroup.
    source = source.replace(
        '_parent_space_group.derived false', '_parent_space_group.derived true'
    )
    model = api.Project.load(ref.project(tmp_path / 'input', source))
    marked = source.replace('_cell.length_b 4', '_cell.length_b 4()')
    loaded_free = api.Project.load(ref.project(tmp_path / 'free-cell', marked))
    assert not loaded_free.structure.cell.length_b.free, (
        'An operator-defined magnetic metric clears a forbidden free cell flag at load'
    )
    moment = model.structure.atom_site_moment['A']
    assert moment.crystalaxis_x.value == pytest.approx(-0.5), (
        'The initial metric-dependent axial tie equals the hand stabiliser solution'
    )
    with pytest.raises((ValueError, RuntimeError), match=r'(?i)metric|symmetry|cell'):
        model.structure.cell.length_b.value = 8
    assert model.structure.cell.length_b.value == 4, (
        'A refused cell edit leaves the old metric unchanged'
    )
    changed = source.replace('_cell.length_b 4', '_cell.length_b 8').replace(
        '_cell.angle_gamma 60', f'_cell.angle_gamma {np.degrees(np.arccos(0.25))}'
    )
    model = api.Project.load(ref.project(tmp_path / 'new-metric', changed))
    moment = model.structure.atom_site_moment['A']
    assert moment.crystalaxis_x.value == pytest.approx(-0.25), (
        'A valid cell replacement recompiles the unit-crystal-axis coefficient immediately'
    )
    model.save_as(tmp_path / 'saved')
    restored = api.Project.load(tmp_path / 'saved')
    assert restored.structure.atom_site_moment['A'].crystalaxis_x.value == pytest.approx(-0.25), (
        'Saving and reloading preserve the new metric-derived dependent component'
    )


def test_non_regenerated_iso_counts_survive_a_fit_and_edit(tmp_path):
    source = (ref.ROOT / 'cosio/isodistort.mcif').read_text()
    text = source.replace('data_isodistort-output', 'data_cosio', 1)
    original = ref.columns(source)
    keys = (
        '_iso_displacivemode_number',
        '_iso_occupancymode_number',
        '_iso_strainmode_number',
        '_iso_rotationalmode_number',
    )
    expected = {key: original[key] for key in keys}
    assert all(value == ['0'] for value in expected.values()), (
        'The independent CoSiO capture explicitly writes zero for every absent distortion family'
    )
    bank = (ref.ROOT / 'experiment.edi').read_text().replace('cosio 1.817226', 'cosio 1.817226()')
    model = api.Project.load(ref.project(tmp_path / 'input', text, bank))
    snapshots = {}
    for step in ('save', 'reopen', 'fit', 'edit'):
        if step == 'fit':
            result = model.analysis.fit()
            assert result.iterations > 0, 'The scaled measured profile completes a real fit'
        if step == 'edit':
            cell = model.structure.cell
            cell.length_a.value += 0.001
        output = tmp_path / step
        model.save_as(output)
        columns = ref.columns((output / 'structures/cosio.edi').read_text())
        snapshots[step] = {key: columns.get(key) for key in keys}
        model = api.Project.load(output)
    assert snapshots == dict.fromkeys(snapshots, expected), (
        'Every retained zero declaration survives each save, reopen, fit and edit'
    )
