"""Replay the Immm hand selection and its returned files against Bilbao."""

from collections import Counter, defaultdict
from itertools import starmap
from pathlib import Path

import edi
import gemmi

from tests.fixtures.magnetic_pnma import reference
from tests.system.py.test_published_same_star import item, key, signed_keys

ROOT = Path(__file__).resolve().parents[2] / 'fixtures/magnetic_k_set/bilbao'
WAVES = ['1/2,0,1/2', '-1/2,0,1/2']


def captured_graph():
    domains = defaultdict(list)
    table = ROOT / 'ho2banio5.tsv'
    for line in table.read_text().splitlines():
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
    captured = captured_graph()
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
