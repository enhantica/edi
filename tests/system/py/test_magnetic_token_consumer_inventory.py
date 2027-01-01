"""Whole-codebase magnetic consumer census, including the paired engine source."""

import json
import os
import re
from pathlib import Path

import edi
import gemmi
import pytest

from tests.fixtures.magnetic_pnma import token_census, token_inputs
from tools.testing.project_fixtures import fixture_project

ROOT = Path(__file__).resolve().parents[3]
ENGINE_ROOT = (
    Path(os.environ['CRYSTA_CONSUMER_SRC']) if os.environ.get('CRYSTA_CONSUMER_SRC') else None
)
HOME = 'magnetic_pnma'


@pytest.fixture(scope='module')
def magnetic_reader_graph():
    sources = token_census.source_tree(ROOT, ENGINE_ROOT)
    return sources, token_census.census(sources)


def supported_magnetic_field_routes():
    # The published IN5078 figure's GSAS export uses a separate time sign
    # and gives a spin-expression display column beside the signed operation.
    published = ROOT / 'tests/fixtures/magnetic_k_set/in5078/SrCo2Fe16O27.mcif'
    block = gemmi.cif.read_file(str(published)).sole_block()
    category = '_magnetic_space_group_symop_operation_'
    expected = {
        (gemmi.Op(xyz).triplet(), int(sign))
        for xyz, sign in block.find(category, ['xyz', 'timereversal'])
    }
    assert {sign for _, sign in expected} == {-1, 1}, (
        'The published GSAS operation loop must exercise both time-reversal signs'
    )
    with pytest.warns(UserWarning, match='mxmymz not read'):
        structure = edi.StructureFactory.from_cif_str(block.as_string())
    signed = [xyz.rsplit(',', 1) for _, xyz in structure.space_group_symop_magn_operation]
    assert (
        len(signed) == len(expected)
        and {(gemmi.Op(xyz).triplet(), int(sign)) for xyz, sign in signed} == expected
    ), 'The independently parsed xyz and time signs determine the admitted operations'
    moment = structure.atom_site_moment['Fe1']
    assert [getattr(moment, f'crystalaxis_{axis}').value for axis in 'xyz'] == pytest.approx(
        [0, 0.3894 * 10.20939, -0.0591 * 32.75442], abs=1e-8
    ), 'Legacy GSAS moment columns must retain the published cell-scaled components'

    components = tuple(f'_atom_site_moment.crystalaxis_{axis}' for axis in 'xyz')
    companions = tuple(f'{tag}_uncertainty' for tag in components)
    authored = token_inputs.BASE + '\n'.join((
        'loop_',
        '_atom_site_moment.label',
        *components,
        *companions,
        'A 1.5 0 0 0.06 0.021 0.003',
        '',
    ))
    with_companions = edi.StructureFactory.from_cif_str(authored)
    row = with_companions.atom_site_moment['A']
    assert [getattr(row, f'crystalaxis_{axis}').uncertainty for axis in 'xyz'] == [
        0.06,
        0.021,
        0.003,
    ], 'Each declared fixed moment companion must populate its own uncertainty'
    return {
        ('cif-factory', '_atom_site_moment.crystalaxis_'),
        ('cif-factory', '_space_group_symop_magn_operation.mxmymz'),
        ('cif-factory', '_space_group_symop_magn_operation.timereversal'),
        *(('native-factory', tag) for tag in companions),
    }


def test_every_magnetic_field_and_consumer_has_qualified_route_witnesses(magnetic_reader_graph):
    sources, graph = magnetic_reader_graph
    nodes, _, roots, reached = graph
    assert roots, 'The census discovers production magnetic readers before judging them'
    # Exact field/function inventory replaces family-level registrations.

    consumer_nodes, _, consumers = token_census.field_consumers(sources, nodes)
    expected_consumers = json.loads(
        (Path(__file__).parents[2] / 'fixtures' / HOME / 'token-consumers.json').read_text()
    )
    normalized = token_census.normalized_consumers(
        consumer_nodes, consumers, expected_consumers['aliases']
    )
    assert normalized == expected_consumers['consumers'], (
        'Every new magnetic field or downstream consumer requires per-field route witnesses: '
        + repr({
            k: v for k, v in normalized.items() if expected_consumers['consumers'].get(k) != v
        })
    )
    exercised = {(route, case.tag) for case in token_inputs.cases() for route in case.routes}
    exercised.update(supported_magnetic_field_routes())
    required_fields = {tag for fields in normalized.values() for tag in fields}
    assert required_fields <= {tag for _, tag in exercised}, (
        'Every discovered field, including additions inside existing readers, has actual input witnesses: '  # noqa: E501 — explicit lexical cases and consumer obligations
        + repr(sorted(required_fields - {tag for _, tag in exercised}))
    )
    for tag, routes in expected_consumers['field_routes'].items():
        assert all((route, tag) in exercised for route in routes), (
            'Every reviewed field has a qualified behaviour witness on each input route: ' + tag
        )
    names = {nodes[key]['name'] for key in reached}
    expected = {'read_magnetic', 'parse_parameter', 'read_number'}
    assert expected <= names, (
        'Generic helpers without magnetic tag literals belong to the census: '
        + repr(sorted(expected - names))
    )


def test_quoted_mark_is_no_parent_number_and_other_text_is_refused():
    # Change just the parent item in the published magnetic CoSiO structure. Versions up to 26.21
    # saved a quoted mark there, so it is kept as text and names no parent (ADR-0016); any other
    # text is a supplied value and refused.
    source = (
        fixture_project('pd-neut-cwl_cosio-d20_scan-213f') / 'structures/cosio.edi'
    ).read_text()
    parent = r'(?m)^(_parent_space_group[.]IT_number[ \t]+)[0-9]+$'
    bare, replacements = re.subn(parent, r'\g<1>?', source)
    assert replacements == 1, 'The published CoSiO phase must supply one typed parent number'
    assert edi.StructureFactory.from_cif_str(bare).atom_site_moment, (
        'A genuine bare absent parent number must leave the published moments readable'
    )
    for mark in ("'?'", '"."'):
        quoted = edi.StructureFactory.from_cif_str(re.sub(parent, rf'\g<1>{mark}', source))
        assert quoted.atom_site_moment, f'The moments stay readable with a number {mark}'
        assert quoted.parent_space_group['it_number'] == mark[1:-1], (
            f'A parent number given as {mark} is kept as its text'
        )
    supplied = re.sub(parent, r"\g<1>'??'", source)
    with pytest.raises(ValueError, match=r'(?s)(?=.*parent)(?=.*[?][?])'):
        edi.StructureFactory.from_cif_str(supplied)


def test_quoted_question_mark_is_no_site_symmetry():
    # ADR-0108 section 12: bare ? is absent, a quoted one is a supplied value, here no operation.
    source = (
        ROOT / 'tests/fixtures/projects/pd-neut-cwl_ceb6-d20/project/structures/ceb6_55_360.edi'
    ).read_text()
    cell = re.compile(r'(?m)^(Ce_1 Ce .* Biso )\S+$')
    bare, replacements = cell.subn(r'\g<1>?', source)
    assert replacements == 1, 'The CeB6 structure must give its first site a saved symmetry'
    assert edi.StructureFactory.from_cif_str(bare).atom_site_moment, (
        'A bare absent site symmetry must leave the moments readable'
    )
    with pytest.raises(ValueError, match=r'not x,y,z'):
        edi.StructureFactory.from_cif_str(cell.sub(r"\g<1>'nonsense'", source))
    with pytest.raises(ValueError, match=r'[?]'):
        edi.StructureFactory.from_cif_str(cell.sub(r"\g<1>'?'", source))


def test_every_magnetic_value_path_reaches_the_decoder_and_strict_number_boundary(
    magnetic_reader_graph,
):
    sources, graph = magnetic_reader_graph
    failures = token_census.unread(token_census.violations(sources, graph))
    assert not failures, (
        'Magnetic values share the one strict decoder of ADR-0108. A new place that decides on a '
        'marker or a number itself needs that decoder, or a reviewed entry in token-readers.json: '
        + '\n'.join(map(str, failures))
    )
