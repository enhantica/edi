"""Follow the published star selection into its exact signed magnetic embedding."""

import re
from fractions import Fraction
from itertools import starmap
from pathlib import Path

import edi
import gemmi
import numpy as np
import pytest

from tests.fixtures.magnetic_pnma import reference

ROOT = Path(__file__).resolve().parents[2] / 'fixtures/magnetic_k_set/published_same_star'
CASES = (
    ('2.42_LaSrFeO4.mcif', 139, 'Fe1', 'Fe', '134.481', 'mX4+'),
    ('3.12_USb.mcif', 225, 'Np1', 'Np', '224.113', 'mX3+'),
)


def rows(block, *tags):
    for tag in tags:
        if values := list(block.find_values(tag)):
            return [gemmi.cif.as_string(value) for value in values]
    return []


def item(block, *tags):
    return next(iter(rows(block, *tags)), '')


def signed_group(block):
    def operations(kind):
        for text in rows(
            block,
            f'_space_group_symop_magn_{kind}.xyz',
            f'_space_group_symop_magn_{kind}_xyz',
        ):
            xyz, sign = text.rsplit(',', 1)
            yield gemmi.Op(xyz), int(sign)

    return [
        (centring.combine(symmetry).wrap(), cs * ms)
        for symmetry, ms in operations('operation')
        for centring, cs in operations('centering')
    ]


def key(op, sign):
    return tuple(value for row in op.rot for value in row), tuple(op.tran), sign


def signed_keys(block):
    return set(starmap(key, signed_group(block)))


def waves(block):
    values = rows(block, '_parent_propagation_vector.kxkykz', '_parent_propagation_vector_kxkykz')
    return [
        ','.join(
            str(Fraction(component)) for component in value.strip('[]').replace(',', ' ').split()
        )
        for value in values
    ]


def embeddings(capture, parent):
    basis = np.diag([2, 2, 1]) if parent == 139 else np.eye(3)
    published_axes = np.array([[1, -1, 0], [1, 1, 0], [0, 0, 1]]) if parent == 139 else np.eye(3)
    into_child = np.linalg.solve(basis, published_axes)
    shifts = [np.zeros(3)]
    if parent == 139:
        shifts.append(np.array([1, 0, 0]))  # second published-cell coset in 2a,2b,c

    def operation(rotation, translation):
        result = gemmi.Op()
        scaled_rotation, scaled_translation = rotation * 24, translation * 24
        assert np.allclose(scaled_rotation, np.rint(scaled_rotation)), (
            'The independently lifted rotation is exactly representable'
        )
        assert np.allclose(scaled_translation, np.rint(scaled_translation)), (
            'The independently lifted translation is exactly representable'
        )
        result.rot = np.rint(scaled_rotation).astype(int).tolist()
        result.tran = np.rint(scaled_translation).astype(int).tolist()
        return result

    lifted = [
        (
            operation(
                into_child @ (np.array(op.rot) / 24) @ np.linalg.inv(into_child),
                into_child @ (np.array(op.tran) / 24 + shift),
            ),
            sign,
        )
        for op, sign in signed_group(capture)
        for shift in shifts
    ]
    # The display card publishes a representative of the class. Generate its
    # allowed domain changes from the independent nuclear group's operations.
    offsets = [[h, k, 0] for h in range(2) for k in range(2)] if parent == 139 else [[0, 0, 0]]
    for op in gemmi.find_spacegroup_by_number(parent).operations():
        rotation = np.linalg.solve(basis, np.array(op.rot) / 24 @ basis)
        for shift in offsets:
            origin = np.linalg.solve(basis, np.array(op.tran) / 24 + shift)
            transform = operation(rotation, origin)
            inverse = transform.inverse()
            yield {
                key(transform.combine(signed).combine(inverse).wrap(), sign)
                for signed, sign in lifted
            }


def moment(structure):
    row = next(iter(structure.atom_site_moment))
    return np.array([getattr(row, f'crystalaxis_{axis}').value for axis in 'xyz'])


def arm_strengths(block, selected, basis):
    spins = [
        rows(
            block, f'_atom_site_moment.crystalaxis_{axis}', f'_atom_site_moment_crystalaxis_{axis}'
        )
        for axis in 'xyz'
    ]
    assert all(len(values) == 1 for values in spins), (
        'The magnetic document has all components of the one representative moment'
    )
    representative = np.array([gemmi.cif.as_number(values[0]) for values in spins])
    label = item(block, '_atom_site_moment.label', '_atom_site_moment_label')
    ids = rows(block, '_atom_site.id', '_atom_site_label', '_atom_site.label')
    assert label in ids, 'The magnetic moment refers to a written atom site'
    position = np.array([
        gemmi.cif.as_number(
            rows(block, f'_atom_site.fract_{axis}', f'_atom_site_fract_{axis}')[ids.index(label)]
        )
        for axis in 'xyz'
    ])
    field = {}
    for op, sign in signed_group(block):
        rotation = np.array(op.rot) / 24
        point = tuple(np.rint(rotation @ position * 24 + op.tran).astype(int) % 24)
        field[point] = sign * round(np.linalg.det(rotation)) * rotation @ representative
    real = np.array(list(field)) / 24 @ basis.T
    moments = np.array(list(field.values()))
    vectors = np.array([[float(Fraction(term)) for term in arm.split(',')] for arm in selected])
    fourier = np.exp(-2j * np.pi * vectors @ real.T) @ moments / len(field)
    return np.linalg.norm(fourier, axis=1)


def parent_block(capture, parent, site, element):
    la = parent == 139
    basis = np.sqrt(2) if la else 1
    length = gemmi.cif.as_number(capture.find_value('_cell_length_a')) / basis
    height = gemmi.cif.as_number(capture.find_value('_cell_length_c'))
    return f'''data_cosio
_edi.schema_version 3
_space_group.name_h_m "{'I 4/m m m' if la else 'F m -3 m'}"
_cell.length_a {length:.12g}
_cell.length_b {length:.12g}
_cell.length_c {height}
_cell.angle_alpha 90
_cell.angle_beta 90
_cell.angle_gamma 90
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
{site} {element} a 0 0 0 1 0 Biso
'''


def check_imports(tmp_path, source, capture, irrep, observed):
    wanted_group = signed_keys(capture)
    wanted_basis = item(capture, '_parent_space_group.child_transform_Pp_abc')
    wanted_waves = waves(capture)
    refusals = []
    for route, read in (
        ('path', lambda: edi.StructureFactory.from_cif_path(source)),
        ('text', lambda: edi.StructureFactory.from_cif_str(source.read_text())),
    ):
        try:
            structure = read()
        except edi.DomainValidationError as error:
            refusals.append(f'{route}: {error}')
            continue
        model = edi.Project.load(reference.project(tmp_path / f'import-{route}'))
        structure.name = 'cosio'
        model.structure = structure
        output = tmp_path / f'written-{route}'
        model.save_as(output)
        written = gemmi.cif.read_file(
            str(next((output / 'structures').glob('*.edi')))
        ).sole_block()
        assert signed_keys(written) == wanted_group, (
            'Both file entrances keep every signed operator'
        )
        assert waves(written) == wanted_waves, (
            'Both file entrances keep the complete published star'
        )
        assert item(written, '_parent_space_group.child_transform_Pp_abc') == wanted_basis, (
            'Native save keeps the exact published child basis'
        )
        assert item(written, '_irrep_id') == irrep, 'The published primary order row survives'
        reopened = edi.Project.load(output)
        assert moment(reopened.structure) == pytest.approx(observed), (
            'The native project reopens with the independently published moment'
        )

    assert refusals == [], 'Both published file entrances admit the independently signed group'


def add_selected(tmp_path, capture, parent, site, element, bns, amplitude):
    wanted_waves = waves(capture)
    project = edi.Project.load(
        reference.project(tmp_path / 'parent', parent_block(capture, parent, site, element))
    )
    graph = edi.magnetic_candidate_graph(project, 'cosio', wanted_waves, [site])
    matching = [i for i, node in enumerate(graph.nodes) if node['bns'] == bns]
    assert len(matching) == 1, 'The selected arms produce the published BNS class'
    names = edi.add_magnetic_candidates(
        project, 'cosio', graph, matching, start_moments=False, parameters='modes'
    )['added']
    assert len(names) == 1, 'The exact published class adds one child'
    child = project.structures[names[0]]
    parameters = [p for p in child.parameters if p.name == 'value' and p.units == 'bohr_magnetons']
    assert len(parameters) == 1, 'The selected child exposes its single magnetic amplitude'
    # The independent capture fixes four equal-length moments per primitive cell.
    parameters[0].value = amplitude
    stored = tmp_path / 'selected'
    project.save_as(stored)
    actual = gemmi.cif.read_file(str(stored / 'structures' / f'{names[0]}.edi')).sole_block()
    assert any(signed_keys(actual) == group for group in embeddings(capture, parent)), (
        'The added representative has an exact signed domain of the published class'
    )
    assert waves(actual) == wanted_waves, 'The added child retains every selected arm'
    return project, names[0], actual


def bns_transform(block):
    scalar = item(block, '_space_group_magn.transform_BNS_Pp_abc')
    if scalar:
        return scalar
    kinds = rows(block, '_space_group_magn_transforms.source')
    transforms = rows(block, '_space_group_magn_transforms.Pp_abc')
    return next(
        (transform for kind, transform in zip(kinds, transforms, strict=True) if kind == 'BNS'),
        '',
    )


def check_reopened(tmp_path, project, selected, bns, amplitude, observed, native):
    wanted_transform = bns_transform(native)
    assert wanted_transform, 'The independently parsed selected EDI block gives its BNS frame'
    if bns == '134.481':
        assert wanted_transform.replace(' ', '') != 'a,b,c;0,0,0', (
            'The selected LaSrFeO4 frame differs from the standard BNS cell'
        )
    report = tmp_path / 'selected.cif'
    project.report.save_cif(report)
    magnetic = next(
        (
            block
            for block in gemmi.cif.read_file(str(report))
            if item(block, '_space_group_magn.number_BNS') == bns
        ),
        None,
    )
    assert magnetic is not None, 'The magnetic CIF report includes the selected signed structure'
    assert signed_keys(magnetic) == signed_keys(native), (
        'The magnetic CIF writer keeps the full selected signed domain'
    )
    assert waves(magnetic) == waves(native), 'The magnetic CIF writer keeps the selected star'
    basis = np.diag([2, 2, 1]) if bns == '134.481' else np.eye(3)
    for block in (native, magnetic):
        assert arm_strengths(block, waves(native), basis) == pytest.approx(
            observed[: len(waves(native))], rel=3e-6
        ), 'Each selected arm carries its independently derived published Fourier magnitude'
    count = item(magnetic, '_iso_magneticmode_number')
    assert (count, bns_transform(magnetic)) == ('1', wanted_transform), (
        'The independently parsed report declares one mode and the exact selected BNS transform'
    )
    assert len(rows(magnetic, '_iso_magneticmode_ID', '_iso_magneticmode.id')) == int(count), (
        'The declaration counts every exported magnetic amplitude row'
    )
    magnetic_path = tmp_path / 'selected.mcif'
    magnetic_path.write_text(magnetic.as_string())
    from_path = edi.StructureFactory.from_cif_path(magnetic_path)
    from_text = edi.StructureFactory.from_cif_str(magnetic.as_string())
    written_moment = np.array([
        gemmi.cif.as_number(
            item(
                native,
                f'_atom_site_moment.crystalaxis_{axis}',
                f'_atom_site_moment_crystalaxis_{axis}',
            )
        )
        for axis in 'xyz'
    ])
    reopened = edi.Project.load(tmp_path / 'selected')
    for structure in (reopened.structures[selected], from_path, from_text):
        values = [
            p.value
            for p in structure.parameters
            if p.name == 'value' and p.units == 'bohr_magnetons'
        ]
        assert values == pytest.approx([amplitude], rel=3e-6), (
            'The selected amplitude survives native and magnetic CIF reopen'
        )
        assert moment(structure) == pytest.approx(written_moment, rel=3e-6, abs=1e-8), (
            'The reopened amplitude preserves the signed written moment components'
        )
        assert np.linalg.norm(moment(structure)) == pytest.approx(np.linalg.norm(observed)), (
            'The reopened amplitude reconstructs the independent moment norm'
        )


@pytest.mark.parametrize('route', ['published', 'selected'])
@pytest.mark.parametrize('case', CASES, ids=['LaSrFeO4', 'USb'])
def test_published_selection_embeds_and_round_trips_in_edi(tmp_path, route, case):
    file, parent, site, element, bns, irrep = case
    source = ROOT / file
    # MAGNDATA's bare bracket vectors need quoting in the independent CIF reader.
    capture_text = re.sub(r'(?m)^(k\d+\s+)(\[[^]\n]+\])', r'\1"\2"', source.read_text())
    capture = gemmi.cif.read_string(capture_text).sole_block()
    observed = np.array([
        gemmi.cif.as_number(item(capture, f'_atom_site_moment.crystalaxis_{axis}'))
        for axis in 'xyz'
    ])
    if route == 'published':
        published_basis = (
            np.array([[1, -1, 0], [1, 1, 0], [0, 0, 1]]) if parent == 139 else np.eye(3)
        )
        assert arm_strengths(capture, waves(capture), published_basis) == pytest.approx(
            observed[: len(waves(capture))]
        ), 'The published signed loops establish an independent component on each selected arm'
        check_imports(tmp_path, source, capture, irrep, observed)
        return
    amplitude = float(2 * np.linalg.norm(observed))
    project, selected, native = add_selected(
        tmp_path, capture, parent, site, element, bns, amplitude
    )
    check_reopened(tmp_path, project, selected, bns, amplitude, observed, native)
