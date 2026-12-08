"""Compare magnetic selections and their returned files with signed Bilbao domains."""

from collections import Counter, defaultdict
from itertools import starmap
from pathlib import Path

import edi
import gemmi

from tests.fixtures.magnetic_pnma import reference
from tests.system.py.test_published_same_star import item, key, signed_keys

ROOT = Path(__file__).resolve().parents[2] / 'fixtures/magnetic_k_set/bilbao'
WAVES = ['1/2,0,1/2', '-1/2,0,1/2']


def captured_graph(name):
    domains = defaultdict(list)
    table = (ROOT / name).read_text()
    assert '# status: complete\n' in table, 'The reference covers the complete Bilbao graph'
    for line in table.splitlines():
        if line.startswith('#'):
            continue
        member, bns, _, _, _, centres, operations = line.split('\t')
        operators = []
        for written in operations.split(';'):
            xyz, sign = written.rsplit(',', 1)
            for shift in centres.split(';'):
                centring = gemmi.Op(
                    ','.join(
                        f'{axis}+{t}' for axis, t in zip('xyz', shift.split(','), strict=True)
                    )
                )
                operators.append((centring.combine(gemmi.Op(xyz)).wrap(), int(sign)))
        domains[member.split('.')[0]].append((bns, set(starmap(key, operators))))
    return domains


def compare_cards(graph, captured):
    expected = Counter((members[0][0], len(members)) for members in captured.values())
    actual = Counter((node['bns'], node['domains']) for node in graph.nodes)
    assert actual == expected, 'The cards preserve every captured BNS identity and domain count'


def test_bilbao_immm_pair_reaches_edi_hand_and_file_graphs(tmp_path):
    captured = captured_graph('ho2banio5.tsv')
    assert len(captured) == 40, 'The complete Bilbao capture gives forty separate classes'
    text = (ROOT / 'ho2banio5-parent.edi').read_text().replace('data_parent', 'data_cosio', 1)
    model = edi.Project.load(reference.project(tmp_path / 'parent', text))
    sites = ['Ni1', 'Ho1']
    hand = edi.magnetic_candidate_graph(model, 'cosio', WAVES, sites)
    candidates = [i for i, node in enumerate(hand.nodes) if node['bns'] == '14.80']
    assert candidates, 'The hand-entered pair exposes the captured 14.80 class'
    names = edi.add_magnetic_candidates(model, 'cosio', hand, candidates[:1], False)['added']
    assert len(names) == 1, 'Adding the selected Bilbao class produces one magnetic child'

    report = tmp_path / 'selected.mcif'
    model.report.save_cif(report)
    magnetic = next(
        (
            block
            for block in gemmi.cif.read_file(str(report))
            if item(block, '_space_group_magn.number_BNS') == '14.80'
        ),
        None,
    )
    assert magnetic is not None, 'The report publishes the selected magnetic BNS block'
    assert any(
        number == '14.80' and signed_keys(magnetic) == operations
        for members in captured.values()
        for number, operations in members
    ), 'The saved child writes an exact signed Bilbao domain'

    report.write_text(magnetic.as_string())
    for child in (
        edi.StructureFactory.from_cif_path(report),
        edi.StructureFactory.from_cif_str(report.read_text()),
    ):
        waves = [row.kxkykz for row in child.parent_propagation_vector.values()]
        assert waves == WAVES, 'Both file entrances restore exactly the two hand-entered waves'
        assert child.parent_space_group['it_number'] == '71', (
            'The selected child keeps the Immm parent of the Bilbao query'
        )
        file_graph = edi.magnetic_candidate_graph(model, 'cosio', waves, sites)
        compare_cards(file_graph, captured)
    compare_cards(hand, captured)


def test_bilbao_p1_pair_reaches_edi_graph_and_report(tmp_path):
    captured = captured_graph('triclinic-control.tsv')
    assert len(captured) == 1, 'The captured P1 pair produces a single conjugacy class'
    text = """data_cosio
_space_group.name_h_m 'P 1'
_cell.length_a 4
_cell.length_b 5
_cell.length_c 7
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
Ni1 Ni a 0 0 0 1 0 Biso
"""
    # These are the two reciprocal half axes that index d = 8 and 10 Å.
    waves = ['1/2,0,0', '0,1/2,0']
    model = edi.Project.load(reference.project(tmp_path / 'p1', text))
    graph = edi.magnetic_candidate_graph(model, 'cosio', waves, ['Ni1'])
    compare_cards(graph, captured)
    added = edi.add_magnetic_candidates(model, 'cosio', graph, [0], False)['added']
    assert len(added) == 1, 'The two-star card can publish its captured subgroup'

    report = tmp_path / 'selected.mcif'
    model.report.save_cif(report)
    magnetic = next(
        block
        for block in gemmi.cif.read_file(str(report))
        if item(block, '_space_group_magn.number_BNS')
    )
    [(expected_bns, expected_ops)] = next(iter(captured.values()))
    assert item(magnetic, '_space_group_magn.number_BNS') == expected_bns, (
        'The reported magnetic block keeps the independently captured BNS identity'
    )
    assert signed_keys(magnetic) == expected_ops, (
        'The P1 child publishes exactly the signed operations recorded by Bilbao'
    )
    child = edi.StructureFactory.from_cif_str(magnetic.as_string())
    assert [row.kxkykz for row in child.parent_propagation_vector.values()] == waves, (
        'Reopening the selected child retains both distinct reciprocal half axes'
    )


def test_bilbao_cubic_sigma_one_arm_reaches_edi_graph_and_report(tmp_path):
    waves = ['1/3,1/3,0']
    file = 'cubic-sigma-one-arm.tsv'
    table = (ROOT / file).read_text()
    assert '# graph comparison vectors: 1/3,1/3,0\n' in table, (
        'The Bilbao reference is bound to the named arm'
    )
    assert '# whole star: false\n' in table, 'The capture covers the single-arm option'
    captured = captured_graph(file)
    assert len(captured) == 51, 'The complete capture has 51 conjugacy classes'
    text = """data_cosio
_edi.schema_version 3
_space_group.name_h_m 'P m -3 m'
_cell.length_a 4
_cell.length_b 4
_cell.length_c 4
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
Ni1 Ni a 0 0 0 1 0 Biso
"""
    model = edi.Project(name='sigma')
    model.structures.add(edi.StructureFactory.from_cif_str(text))
    graph = edi.magnetic_candidate_graph(
        model, 'cosio', waves, ['Ni1'], with_zero_moment_groups=True
    )
    assert graph.parent_cells == 9, (
        'The graph keeps the nine conventional cells of the working basis'
    )
    assert graph.cell == '3a,3b,c;0,0,0', 'The graph uses the working cell of the signed capture'
    compare_cards(graph, captured)

    # Bilbao 51.1 gives primitive a-b,a+2b,c in parent axes. The graph uses 3a,3b,c.
    # In that working cell the P1 class has three positive lattice translations.
    signed_domain = """data_sigma_domain
_cell_length_a 12
_cell_length_b 12
_cell_length_c 4
_cell_angle_alpha 90
_cell_angle_beta 90
_cell_angle_gamma 90
_space_group_name_H-M_alt 'P 1'
_space_group_IT_number 1
_space_group_magn.number_BNS 1.1
_space_group_magn.name_BNS P1
_space_group_magn.transform_BNS_Pp_abc '1/3a-1/3b,1/3a+2/3b,c;0,0,0'
_parent_space_group.name_H-M_alt 'P m -3 m'
_parent_space_group.IT_number 221
_parent_space_group.child_transform_Pp_abc '3a,3b,c;0,0,0'
loop_
_parent_propagation_vector.id
_parent_propagation_vector.kxkykz
1 1/3,1/3,0
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
1 x,y,z,+1
2 x+1/3,y+2/3,z,+1
3 x+2/3,y+1/3,z,+1
loop_
_atom_site_label
_atom_site_type_symbol
_atom_site_fract_x
_atom_site_fract_y
_atom_site_fract_z
Ni1 Ni 0 0 0
loop_
_atom_site_moment.label
_atom_site_moment.crystalaxis_x
_atom_site_moment.crystalaxis_y
_atom_site_moment.crystalaxis_z
Ni1 1 0 0
"""
    model.structures.add(edi.StructureFactory.from_cif_str(signed_domain))
    report = tmp_path / 'selected.mcif'
    model.report.save_cif(report)
    magnetic = next(
        block
        for block in gemmi.cif.read_file(str(report))
        if item(block, '_space_group_magn.number_BNS') == '1.1'
    )
    assert any(
        number == '1.1' and signed_keys(magnetic) == operations
        for members in captured.values()
        for number, operations in members
    ), 'The saved child writes a signed P1 domain from the capture'
    child = edi.StructureFactory.from_cif_str(magnetic.as_string())
    assert [row.kxkykz for row in child.parent_propagation_vector.values()] == waves, (
        'The saved child still carries the single queried wave'
    )
