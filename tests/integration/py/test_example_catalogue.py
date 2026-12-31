"""The owner-selected cases retain their identity across each public form."""

import copy
import hashlib
import importlib.util
import json
import operator
import re
import shlex
from functools import partial
from pathlib import Path

import pytest
import yaml

from tests.fixtures import experiment_blocks
from tests.fixtures.example_catalogue.current_selection import (
    APP_ONLY_IDS,
    LAMN_3T2,
    NEW_PROJECTS,
    NIO_TYPE_IV,
    WISH_MODE_FIT,
    WISH_SERIES,
    WITHOUT_TUTORIAL,
    public_case_ids,
    tutorial_case_ids,
)
from tests.fixtures.example_catalogue.fullprof_hold_references import retained_expected_bytes
from tests.fixtures.example_catalogue.retained_bytes import retained_bytes
from tests.fixtures.example_catalogue.tutorial_identity import assert_case_downloads
from tests.fixtures.excluded_display.historical_bytes import historical_excluded_bytes
from tools.testing import project_fixtures
from tools.testing.project_fixtures import published_example_ids

pytestmark = pytest.mark.live_examples(
    'The published catalogues must match the independent case, source and tag declarations.'
)

ROOT = Path(__file__).resolve().parents[3]
CLI = ROOT / 'docs/user/cli'
TUTORIALS = ROOT / 'docs/user/tutorials'
FIXTURE = ROOT / 'tests/fixtures/example_catalogue'
SELECTED = [case for case in public_case_ids() if case not in {NIO_TYPE_IV, WISH_MODE_FIT}]
REFERENCE_SELECTED = json.loads((FIXTURE / 'catalogue-selection.json').read_text())[
    'fullprof_cases'
]
RETAINED = json.loads((FIXTURE / 'retained-projects.json').read_text())['projects']


def registry(root=ROOT):
    return yaml.safe_load((root / 'docs/user/cli/projects.yml').read_text())['projects']


def selected(root=ROOT):
    return [row['id'] for row in registry(root) if row.get('user-facing') is True]


def app_cases(root=ROOT):
    declared = [row['id'] for row in registry(root) if 'app-only' in row]
    assert declared == list(APP_ONLY_IDS), (
        'Only sucrose and the measured WISH series may appear as app-only examples'
    )
    actual = selected(root)
    assert actual == public_case_ids(), (
        'The catalogue must retain the independently declared case identities and order'
    )
    return [
        row['id']
        for row in registry(root)
        if row.get('user-facing') is True or row['id'] in declared
    ]


def page_cases(path):
    links = re.findall(r'\]\(([^)]+)\)', path.read_text())
    cases = []
    for link in links:
        for part in link.split('/'):
            candidate = re.sub(r'\.(?:py|ipynb|md)$', '', part)
            if candidate.startswith(('pd-', 'sc-')) and candidate not in cases:
                cases.append(candidate)
    return cases


@pytest.mark.parametrize('surface', ['registry', 'metadata', 'cli-page', 'tutorial-page'])
def test_selected_cases_and_order_match_the_independent_owner_selection(
    surface, tmp_path, monkeypatch, request
):
    if surface == 'registry':
        actual = selected()
    elif surface == 'metadata':
        actual = list(published_example_ids())
    else:
        actual = page_cases((CLI if surface == 'cli-page' else TUTORIALS) / 'index.md')
    expected = {
        'metadata': app_cases,
        'cli-page': app_cases,
        'tutorial-page': tutorial_case_ids,
    }.get(surface, public_case_ids)()
    assert actual == expected, (
        'Every catalogue and the app retain the same owner-selected cases in order'
    )
    if surface == 'metadata':
        check_live_quality_collection(tmp_path, actual[0], monkeypatch, request.session)


def check_live_quality_collection(tmp_path, removed, monkeypatch, session):
    source = ROOT / 'app/examples/metadata.json'
    catalogue = json.loads(source.read_text(encoding='utf-8'))
    added = 'pd-neut-cwl_collection-control'
    catalogue['examples'][added] = catalogue['examples'].pop(removed)
    copy_path = tmp_path / source.relative_to(ROOT)
    copy_path.parent.mkdir(parents=True)
    copy_path.write_text(json.dumps(catalogue), encoding='utf-8')
    gate = ROOT / 'tests/system/slow/test_live_example_quality.py'
    collector = pytest.Module.from_parent(session, path=gate)
    monkeypatch.setattr(
        project_fixtures, 'published_example_ids', partial(published_example_ids, tmp_path)
    )
    spec = importlib.util.spec_from_file_location('live_quality_collection_control', gate)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    collector.obj = module
    names = {item.name for item in collector.collect()}
    assert f'test_live_example_quality[{added}]' in names, (
        'A newly published example gains a live quality case'
    )
    assert f'test_live_example_quality[{removed}]' not in names, (
        'A removed publication stops being collected for live quality'
    )


@pytest.mark.parametrize('case', [*SELECTED, LAMN_3T2])
def test_each_case_has_one_project_and_matching_tutorial_sources(case):
    directory = CLI / case
    for name in ['project/project.edi', 'index.md', 'PROVENANCE.md']:
        assert (directory / name).is_file(), 'Every selected case must have its project and guide'
    metadata = dict(
        shlex.split(line)
        for line in (directory / 'project/project.edi').read_text().splitlines()
        if line.startswith('_metadata.')
    )
    assert metadata['_metadata.name'] == case, 'The project and catalogue must use one case id'
    author = (
        metadata.get('_metadata.authors', '.')
        if case == LAMN_3T2
        else metadata['_metadata.authors']
    )
    assert author == '.', 'Example authors retain the chosen explicit or implicit CIF null'
    source = TUTORIALS / f'{case}.py'
    notebook = TUTORIALS / f'{case}.ipynb'
    if case in WITHOUT_TUTORIAL:
        assert not source.exists() and not notebook.exists(), (
            'An example compared on a verification page must not keep a tutorial'
        )
        return
    assert source.is_file() and notebook.is_file(), (
        'Every selected case must have both tutorial forms'
    )
    assert_case_downloads(case, source.read_text(), ROOT)
    cells = json.loads(notebook.read_text())['cells']
    code = '\n'.join(''.join(cell['source']) for cell in cells if cell['cell_type'] == 'code')
    assert_case_downloads(case, code, ROOT)
    assert all(not cell.get('outputs') for cell in cells), (
        'Disabled tutorials must have no saved outputs'
    )


def test_exclusions_name_every_selected_notebook_and_its_runner():
    rows = yaml.safe_load((TUTORIALS / 'execution-exclusions.yml').read_text())['excluded']
    expected = {
        f'{case}.ipynb': 'sequential-scan-tutorial' if '_scan' in case else 'tutorial-runner'
        for case in tutorial_case_ids()
    }
    assert len(rows) == len(expected), 'Every selected tutorial must have exactly one exclusion'
    assert {row['notebook']: row['unblocked_by'] for row in rows} == expected, (
        'Only selected tutorials may be excluded, with the matching ordinary or scan runner'
    )


@pytest.mark.parametrize(
    'record',
    [row for row in RETAINED if row['id'] != 'pd-xray-cwl_latp_scan-4f'],
    ids=operator.itemgetter('id'),
)
def test_old_projects_keep_their_files_pins_and_execution(record):
    case = record['id']
    directory = CLI / case
    paths = {
        path.relative_to(directory).as_posix(): path
        for path in experiment_blocks.source_files(directory / 'project')
    }
    paths['expected.json'] = directory / 'expected.json'
    assert set(paths) == set(record['sha256']), (
        'Retained fixtures must keep their complete original file inventory'
    )
    restored = {}
    for name, path in paths.items():
        relative = path.relative_to(ROOT)
        live = experiment_blocks.read_source(path)
        raw = retained_bytes(relative, retained_expected_bytes(relative, live))
        digest = hashlib.sha256(raw).hexdigest()
        if digest != record['sha256'][name]:
            raw = historical_excluded_bytes(name.removeprefix('project/'), raw)
        restored[name] = hashlib.sha256(raw).hexdigest()
    assert restored == record['sha256'], (
        'Retained fixture models and numerical expectations must remain byte-identical'
    )
    if case == 'pd-xray-cwl_lif_single':
        lif_retention_controls(record)
    live = next(row for row in registry() if row['id'] == case)
    assert live['executing'] == record['executing'], (
        'Existing fixture tests must keep their execution status'
    )
    assert live.get('offline', False) == record.get('offline', False), (
        'Existing fixture cadence must be preserved'
    )
    assert not live.get('user-facing', False), 'Old variants must leave the user catalogue'
    assert not (directory / 'index.md').exists(), 'Fixture pages must leave the user navigation'
    assert (directory / 'README.md').is_file(), (
        'Fixture instructions must remain beside the project'
    )


def lif_retention_controls(record):
    name = 'docs/user/cli/pd-xray-cwl_lif_single/expected.json'
    current = (ROOT / name).read_bytes()
    row = json.loads((FIXTURE / 'retention-adaptations.json').read_text())['files'][name]
    original = row['before'].encode()
    assert hashlib.sha256(original).hexdigest() == record['sha256']['expected.json'], (
        'The LiF adaptation preserves the immutable original complete retention hash'
    )
    assert retained_bytes(name, current) == original, (
        'Only the complete documented LiF replacement restores the original retained bytes'
    )
    old, new = json.loads(original), json.loads(current)
    projected = copy.deepcopy(old)
    quantities = projected['variants']['fast-descent']['quantities']
    assert quantities['iterations'] == {
        'value': 5.0,
        'kind': 'regression-pin',
        'tol_abs': 0.0,
        'tol_rel': None,
    }, 'The retained LiF witness keeps its exact original five-iteration pin'
    quantities['iterations'] = {
        'value': 4.5,
        'kind': 'regression-pin',
        'tol_abs': 0.5,
        'tol_rel': None,
    }
    assert projected == new, (
        'The LiF retention adaptation changes only the documented iteration midpoint/radius; '
        'every quality pin, physical reference, tolerance and other field stays exact'
    )
    damaged = [original, current + b' ', current.replace(b'"schema": 1', b'"schema": 2')]
    for field, key, value in (
        ('iterations', 'value', 4.0),
        ('iterations', 'value', 5.5),
        ('iterations', 'tol_abs', 1.5),
        ('iterations', 'kind', 'reference'),
        ('reduced_chi_square', 'value', 0.0),
        ('reduced_chi_square', 'tol_abs', 1e-6),
        ('rwp', 'value', 0.0),
        ('rwp', 'tol_abs', 1e-6),
        ('param.setup_wavelength_2_to_1_ratio.value', 'value', 0.75),
        ('param.mu_r.value', 'tol_abs', 0.1),
    ):
        changed = copy.deepcopy(new)
        changed['variants']['fast-descent']['quantities'][field][key] = value
        damaged.append((json.dumps(changed, indent=2) + '\n').encode())
    for changed in damaged:
        with pytest.raises(AssertionError, match='exact committed pin or descriptive adaptation'):
            retained_bytes(name, changed)


@pytest.mark.parametrize('case', SELECTED)
def test_committed_data_has_a_source_and_content_digest(case):
    directory = CLI / case
    provenance = (directory / 'PROVENANCE.md').read_text()
    assert '## Sources' in provenance, (
        'Each case must document its data sources in a Sources section'
    )
    sources = provenance.split('## Sources', 1)[1]
    for path in (directory / 'data').rglob('*'):
        if path.is_file():
            assert (
                path.name in sources and hashlib.sha256(path.read_bytes()).hexdigest() in sources
            ), 'Every committed dataset must be named with its actual content digest'


# Keep the node IDs used by the runtime bank after the chip labels change.
@pytest.mark.parametrize(
    ('value', 'label'),
    [
        pytest.param('crystal', 'crystal', id='crystal-Crystal structure'),
        pytest.param('magnetic', 'magnetic', id='magnetic-Magnetic structure'),
    ],
)
def test_magnetic_structure_tag_registry_defines_labels_icons_and_tones(value, label):
    registry = json.loads((ROOT / 'app/examples/tags.json').read_text())
    family = registry['tags'].get('structure', {})
    assert value in family, 'The example tag registry declares both structure values'
    tag = family[value]
    assert tag['label'] == label, 'Structure chips use the owner-requested labels'
    assert tag.get('meaning'), 'Each structure chip has an explanatory meaning'
    assert tag.get('icon') == {'crystal': 'ed:structure', 'magnetic': 'ed:magnetic'}[value], (
        'Structure chips use the same structure and magnet symbols as the Structure page'
    )
    assert tag.get('tone') in registry['tones'], 'Structure chips use a registered colour tone'


def test_magnetic_structure_membership_and_filter_counts_have_independent_expectations():
    examples = json.loads((ROOT / 'app/examples/metadata.json').read_text())['examples']
    known = {
        NIO_TYPE_IV,
        'pd-neut-cwl_cosio-d20_2k',
        'pd-neut-cwl_cosio-d20_scan-213f',
        'sc-neut-cwl_cosio-heidi',
        WISH_MODE_FIT,
        WISH_SERIES,
        *NEW_PROJECTS,
    }
    assert known <= examples.keys(), 'Every declared magnetic example appears in Examples'
    for name, row in examples.items():
        expected = {'crystal', 'magnetic'} if name in known else {'crystal'}
        assert set(row['values'].get('structure', [])) == expected, (
            'Every example is crystal and each magnetic example carries both structure tags'
        )
    for name in known & examples.keys():
        row = examples[name]
        assert all(
            row.get(field)
            for field in ['samples', 'origin', 'detail', 'values', 'sources', 'searchAliases']
        ), 'Magnetic Examples entries provide the same complete descriptive metadata'
