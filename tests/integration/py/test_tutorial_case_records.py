"""Gate 1: ADR-0080 and the owner's complete inventory, independent of its builder."""

import json
import shlex
import shutil

import pytest
import yaml

from tests.fixtures.example_catalogue.current_selection import public_case_ids
from tests.fixtures.tutorial_cases.contract import (
    CASES,
    CONTRACT,
    ROOT,
    SURFACE_INTERFACE,
    case_record,
    declared_interfaces,
    interfaces_for,
    pin_quantities,
    read_records,
)

pytestmark = pytest.mark.live_examples(
    'Published case records must agree with the tutorial registry and released inputs.'
)


def test_owner_inventory_has_every_public_case_once_in_order():
    actual = [row['id'] for row in read_records()]
    assert actual == public_case_ids() and len(set(actual)) == len(actual), (
        'Gate 1: each owner-selected case has exactly one record in catalogue order'
    )
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())['projects']
    assert set(actual) == {row['id'] for row in registry if row.get('user-facing') is True}, (
        'Gate 1: records cover exactly the public cases, excluding internal verification starts'
    )
    assert actual == [row['id'] for row in registry if row.get('user-facing') is True], (
        'Gate 1: record positions retain the declared registry order'
    )
    assert [row['order'] for row in read_records()] == list(range(1, len(actual) + 1)), (
        'Gate 1: every record carries its unique registry position'
    )


@pytest.fixture(scope='module')
def provenance_records():
    return {row['id']: row for row in read_records()}


@pytest.mark.parametrize('case', CASES)
def test_case_record_retains_its_complete_authored_provenance(case, provenance_records):
    document = ROOT / 'docs/user/cli' / case / 'PROVENANCE.md'
    assert document.is_file(), 'Case record retains its complete authored provenance.'
    assert provenance_records[case].get('provenance') == document.read_text(encoding='utf-8'), (
        'The portable case record must retain its source and uncertainty disclosures exactly'
    )


@pytest.mark.parametrize('state', ['missing', 'empty'])
def test_case_checker_refuses_missing_authored_provenance(tmp_path, state):
    from tools.checks import case_records  # noqa: PLC0415 - exercise the real producer/checker

    case = 'pd-neut-cwl_lbco-hrpt'
    folder = tmp_path / 'docs/user/cli' / case
    shutil.copytree(ROOT / 'docs/user/cli' / case, folder)
    provenance = folder / 'PROVENANCE.md'
    if state == 'missing':
        provenance.unlink()
    else:
        provenance.write_text('')
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())
    registry['projects'] = [row for row in registry['projects'] if row['id'] == case]
    (folder.parent / 'projects.yml').write_text(yaml.safe_dump(registry))
    vocabulary = tmp_path / 'app/examples'
    vocabulary.mkdir(parents=True)
    for name in ('metadata.json', 'tags.json'):
        shutil.copyfile(ROOT / 'app/examples' / name, vocabulary / name)
    metadata = json.loads((vocabulary / 'metadata.json').read_text())
    metadata['examples'] = {case: metadata['examples'][case]}
    (vocabulary / 'metadata.json').write_text(json.dumps(metadata))
    assert case_records.records(tmp_path)[0]['provenance'] in {None, ''}, (
        'Case checker refuses missing authored provenance.'
    )
    assert f'{case}: has no authored PROVENANCE.md disclosure' in case_records.problems(
        tmp_path
    ), 'Case checker refuses missing authored provenance.'


def test_tutorial_intro_retains_caveats_without_code_or_stage_content():
    from tools.docs.lesson_pages import starting_state  # noqa: PLC0415

    caveat = 'The 2.5 K uncertainties are estimated from 55 K.'
    consequence = 'Fitted moment uncertainties inherit that estimate.'
    record = {
        'start': {'note': caveat + ' ' + consequence},
        'steps': [{'action': 'Stage content must stay out.', 'python': 'raise RuntimeError()'}],
    }
    assert starting_state(record) == ['## Starting state', '', caveat + ' ' + consequence, ''], (
        'The generated starting-state frame retains caveats without code or later stage content'
    )


@pytest.mark.parametrize('case', CASES)
def test_each_case_record_has_all_fields_and_its_declared_tutorials(case):  # noqa: PLR0914 - complete record boundary
    record = case_record(case)
    required = {
        'schema',
        'id',
        'order',
        'diffraction_lib',
        'structures',
        'experiments',
        'data',
        'tags',
        'structure_from',
        'data_from',
        'pin',
        'tutorials',
    }
    assert required <= record.keys() and record['schema'] == 'edi-case/1', (
        'Gate 1: a complete case uses the declared versioned record and every required field'
    )
    outline = record['diffraction_lib']
    assert outline.get('tutorial') and outline.get('match') in {'same', 'follows'}, (
        'Gate 1: every case names its published tutorial or declared outline predecessor'
    )
    directory = ROOT / 'docs/user/cli' / case / 'project'
    assert (directory / 'project.edi').is_file(), 'Gate 1: each case has a real example project'
    fields = dict(
        shlex.split(line)
        for line in (directory / 'project.edi').read_text().splitlines()
        if line.startswith('_metadata.name ')
    )
    assert fields.get('_metadata.name') == case, 'Gate 1: the example and its record share one id'
    for category, field in [('structures', 'structures'), ('experiments', 'experiments')]:
        expected = [
            case + '-' + path.stem for path in sorted((directory / category).glob('*.edi'))
        ]
        assert expected and record[field] == expected, (
            'Gate 1: structures and experiments name every real collection entity in file order'
        )
    assert isinstance(record['data'], list) and (
        case in CONTRACT['simulations'] or record['data']
    ), 'Gate 1: measured cases name collection data; simulations may have none'
    assert record['structure_from'] == (
        'hand' if case == 'pd-neut-cwl_lbco-hrpt' else 'collection'
    ), 'Gate 1: only LBCO HRPT builds its structure by hand'
    expected_data = ['collection', 'file'] if case == 'pd-neut-tof_si-sepd' else ['collection']
    assert record['data_from'] == expected_data, (
        'Gate 1: every case uses collection data and Si SEPD also teaches local-file loading'
    )
    assert isinstance(record['pin'], dict) and record['pin'], (
        'Gate 1: no record may silently omit its regression pin and source provenance'
    )
    expected = json.loads((ROOT / 'docs/user/cli' / case / 'expected.json').read_text())
    source = expected.get('source', {}).get('pins')
    assert isinstance(source, dict) and {'commit', 'reason', 'values'} <= record['pin'].keys(), (
        'Gate 1: the pin field carries its source commit, reason and regression values'
    )
    assert all(record['pin'][key] == source.get(key) for key in ['commit', 'reason']), (
        'Gate 1: record pin provenance comes unchanged from its committed pin source'
    )
    quantities = pin_quantities(expected, simulation=case in CONTRACT['simulations'])
    assert quantities and record['pin']['values'] == {
        name: quantity['value'] for name, quantity in quantities.items()
    }, 'Gate 1: the record carries exactly its labelled regression values, including simulations'
    declared = interfaces_for(case)
    assert set(declared_interfaces(record)) == set(declared), (
        'Gate 1: exported interfaces retain the independent case declaration and default'
    )
    expected_tutorials = {
        key: pattern.format(case=case)
        for key, pattern in CONTRACT['tutorials'].items()
        if SURFACE_INTERFACE[key] in declared
    }
    assert set(record['tutorials']) <= set(CONTRACT['tutorials']) and all(
        record['tutorials'].get(key) == value for key, value in expected_tutorials.items()
    ), 'Gate 1: each declared interface retains its tutorial paths and shared case id'
    for surface in set(expected_tutorials) & {'python', 'script', 'notebook'}:
        assert (ROOT / expected_tutorials[surface]).is_file(), (
            'Gate 1: every declared tutorial artefact must exist: ' + case + ' ' + surface
        )
    if 'app' not in declared:
        return
    app = json.loads((ROOT / 'app/tutorials/manifest.json').read_text())['tutorials']
    lesson_root = ROOT / 'docs/user/lessons'
    migration = yaml.safe_load((lesson_root / 'case-successors.yml').read_text())['successors']
    assert case in migration, 'Every retired case has an independently declared numbered successor'
    lesson = str(migration[case]['lesson'])
    source = lesson_root / 'records' / f'{lesson}.yml'
    assert source.is_file(), 'A retired case has a current authored lesson record'
    authored = yaml.safe_load(source.read_text())
    matches = [row for row in app if row.get('id') == 'lesson-' + lesson]
    assert len(matches) == 1, 'The independently declared successor has one built-in App entry'
    tour = ROOT / 'app/tutorials' / matches[0]['tour']
    assert tour.is_file(), 'The current numbered lesson has its built-in App card file'
    delivered = json.loads(tour.read_text())['pages']
    fields = ('title', 'text', 'target')
    expected_cards = [
        tuple(card.get(field, '') for field in fields)
        for step in authored['steps']
        for card in step.get('callouts', [])
    ]
    assert (
        expected_cards
        and [
            tuple(card.get(field, '') for field in fields)
            for section in delivered
            for card in section['steps']
        ]
        == expected_cards
    ), 'The built-in successor keeps each authored card, target and instruction in order'


@pytest.mark.parametrize('case', CASES)
def test_each_record_carries_the_complete_ordered_tag_set(case):
    tags = case_record(case)['tags']
    assert tags and all(set(tag) == {'facet', 'value', 'label'} for tag in tags), (
        'Gate 1: each tag carries its facet, semantic value and exact displayed label'
    )
    vocabulary = json.loads((ROOT / 'app/examples/tags.json').read_text())['tags']
    for tag in tags:
        facet, value = tag['facet'], tag['value']
        assert value in vocabulary.get(facet, {}), (
            f'Gate 1: the record publishes only declared tag values, got {case} {facet}={value!r}'
        )
        assert tag['label'] == vocabulary[facet][value]['label'], (
            'Gate 1: tag labels retain the exact spelling from the shared vocabulary'
        )
    facets = [tag['facet'] for tag in tags]
    # ADR-0054 gives neutron measurements a polarisation; X-ray measurements have no such tag.
    neutron = 'neut' in case.split('_', 1)[0].split('-')
    order = [facet for facet in CONTRACT['facets'] if facet != 'polarisation' or neutron]
    assert list(dict.fromkeys(facets)) == order and facets == sorted(facets, key=order.index), (
        'Gate 1: the complete tag set follows Structure, Experiment and Analysis page order'
    )
    assert len({(tag['facet'], tag['value']) for tag in tags}) == len(tags), (
        'Gate 1: repeated or conflicting copies cannot inflate a case tag set'
    )
    assert [tag['value'] for tag in tags if tag['facet'] == 'dimensionality'] == ['1d'], (
        'Gate 1: each case declares its supported one-dimensional measurement'
    )
    assert [tag['value'] for tag in tags if tag['facet'] == 'polarisation'] == (
        ['unpolarised'] if neutron else []
    ), 'Gate 1: unpolarised neutrons have a tag and X-ray polarisation is omitted'
    purpose = [tag['label'] for tag in tags if tag['facet'] == 'purpose']
    assert purpose == ['simulation' if case in CONTRACT['simulations'] else 'fitting'], (
        'Gate 1: exactly LBCO powder and TbTi HEIDI single crystal are simulations'
    )
