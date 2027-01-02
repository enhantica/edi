"""Scoped leaf actors keep their subjects; aggregate checks retain the whole inventory."""

from types import SimpleNamespace as Record
from zipfile import ZipFile

import pytest

from tests.fixtures.e04_t1 import project_actor as actor
from tests.fixtures.example_catalogue.current_selection import (
    LE_BAIL_APP,
    PAWLEY_APP,
    SUCROSE_PAWLEY,
)
from tools.ci import qt_tier

APP = 'test_every_example_opens_through_its_page_row:magnetic'
RETAINED = 'test_retained_fixture_directories_keep_their_independent_project_population:legacy'
VERIFICATION = (
    'test_verification_directories_keep_their_independent_project_population:verification'
)


@pytest.mark.live_examples('The published collection must pack the actual shipped project bytes.')
def test_live_population_inventory_matches_the_complete_declared_roster(tmp_path):
    assert actor.LIVE['ids'] == list(actor.APP_IDS), (
        'The QML and Python actors use the same independently declared live roster in order'
    )
    assert len(actor.BY_ID) == len(actor.PROJECTS) and set(actor.APP_IDS) <= actor.BY_ID.keys(), (
        'Every live row has one project witness and no supplementation replaces a retained witness'
    )
    assert all(
        actor.project_actor_case(identity) == actor.PREFIXES['retained'] + ':' + identity
        for identity in (LE_BAIL_APP, PAWLEY_APP)
    ), 'Both retired examples retain their full directory actor'
    cases = [actor.project_actor_case(case) for case in (SUCROSE_PAWLEY, LE_BAIL_APP, PAWLEY_APP)]
    collection = actor.project_collection(tmp_path, cases, published=True)
    archives = sorted((collection / 'projects').glob('*.zip'))
    assert [archive.stem for archive in archives] == [SUCROSE_PAWLEY], (
        'The scoped collection supplies the sucrose row and omits the retained directory cases'
    )
    relative = 'experiments/bm11.edi'
    source = actor.ROOT / 'docs/user/cli' / SUCROSE_PAWLEY / 'project' / relative
    with ZipFile(archives[0]) as archive:
        assert archive.read(f'{SUCROSE_PAWLEY}/{relative}') == source.read_bytes(), (
            'The downloaded sucrose archive retains the committed measured experiment'
        )


def test_the_qt_tier_serves_the_copies_the_values_are_read_from(tmp_path, monkeypatch):
    example = 'pd-neut-tof_si-sepd'
    monkeypatch.setattr(actor, 'PROJECT_CASES', [actor.project_actor_case(example)])
    monkeypatch.delenv('EDI_ONLINE_SOURCES', raising=False)
    case = actor.ROOT / 'tests/fixtures/app_cases/tst_e04_t1_projects.qml'
    sources = qt_tier.native_environment(case, tmp_path)['EDI_ONLINE_SOURCES']
    served = tmp_path / 'collection'
    assert sources == f'cod={served.as_uri()};easydiffraction={served.as_uri()}', (
        'The file run alone opens the examples of its own collection'
    )
    fixed = actor.ROOT / 'tests/fixtures/projects' / example / 'project'
    with ZipFile(served / f'projects/{example}.zip') as archive:
        opened = {name: archive.read(name) for name in archive.namelist()}
    assert opened == {
        f'{example}/{file.relative_to(fixed).as_posix()}': file.read_bytes()
        for file in fixed.rglob('*')
        if file.is_file()
    }, 'The app opens the fixed copy of an example, whose values the case expects'


@pytest.fixture
def inventory(monkeypatch):
    monkeypatch.setattr(actor, 'PROJECT_CASES', [APP, RETAINED, VERIFICATION, 'control'])
    monkeypatch.setattr(actor, 'COMMON_CASES', ['control'])
    monkeypatch.setattr(actor, 'APP_IDS', ('magnetic',))


def item(name, key=None, identity=None, *, uses=True):
    return Record(
        originalname=name,
        callspec=Record(params={key: identity}),
        fixturenames=['existing_projects_run'] if uses else [],
    )


@pytest.mark.usefixtures('inventory')
@pytest.mark.parametrize(
    ('name', 'key', 'identity', 'expected'),
    [
        (
            'test_each_registered_example_executes_in_the_production_host',
            'example_id',
            'magnetic',
            APP,
        ),
        (
            'test_verification_directory_executes_in_the_production_host',
            'example_id',
            'verification',
            VERIFICATION,
        ),
        (
            'test_retained_fixture_directory_executes_in_the_production_host',
            'example_id',
            'legacy',
            RETAINED,
        ),
        (
            'test_existing_project_receipts_cover_every_registered_example',
            'example',
            'magnetic',
            APP,
        ),
        (
            'test_existing_project_receipts_cover_every_registered_example',
            'example',
            'legacy',
            RETAINED,
        ),
        (
            'test_verification_directory_receipt_retains_every_original_project',
            'example',
            'verification',
            VERIFICATION,
        ),
    ],
)
def test_each_leaf_keeps_exactly_its_requested_native_case(name, key, identity, expected):
    actual = actor.project_cases_for_session(Record(items=[item(name, key, identity)]))
    assert actual == (expected,), 'Every leaf retains its exact native actor and project identity'


@pytest.mark.usefixtures('inventory')
def test_the_shared_check_runs_the_cases_without_a_leaf_check():
    shared = Record(items=[item('test_existing_projects_open_and_populate_pages')])
    assert actor.project_cases_for_session(shared) == ('control',), (
        'The shared check runs only the common cases; every project has its own leaf check'
    )


def test_every_case_is_a_common_one_or_one_project_with_a_leaf_check():
    projects = [actor.project_actor_case(project['id']) for project in actor.PROJECTS]
    assert sorted(actor.PROJECT_CASES) == sorted(projects + actor.COMMON_CASES), (
        'No case is left without a check that asks for it'
    )


@pytest.mark.usefixtures('inventory')
def test_unknown_consumers_keep_every_native_case():
    assert actor.project_cases_for_session(Record(items=[item('new_consumer')])) == (
        APP,
        RETAINED,
        VERIFICATION,
        'control',
    ), 'An unknown consumer must retain all actors and controls'


@pytest.mark.usefixtures('inventory')
def test_shared_requests_deduplicate_without_losing_cases_or_inventory_order():
    leaves = [
        item('test_existing_project_receipts_cover_every_registered_example', 'example', 'legacy'),
        item(
            'test_each_registered_example_executes_in_the_production_host',
            'example_id',
            'magnetic',
        ),
        item(
            'test_existing_project_receipts_cover_every_registered_example', 'example', 'magnetic'
        ),
        item('unrelated', uses=False),
    ]
    assert actor.project_cases_for_session(Record(items=leaves)) == (APP, RETAINED), (
        'Shared fixtures execute the union of requested actors once in declared inventory order'
    )


@pytest.mark.usefixtures('inventory')
def test_unknown_project_identity_refuses_instead_of_dropping_the_leaf():
    session = Record(
        items=[
            item(
                'test_each_registered_example_executes_in_the_production_host',
                'example_id',
                'missing',
            )
        ]
    )
    with pytest.raises(AssertionError, match='declared project inventory'):
        actor.project_cases_for_session(session)
