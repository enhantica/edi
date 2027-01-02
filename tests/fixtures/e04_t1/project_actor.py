"""Run the project-page checks once per test session and selected case."""

import json
import os
import subprocess
from contextlib import nullcontext
from functools import cache
from pathlib import Path
from tempfile import TemporaryDirectory
from threading import Lock
from zipfile import ZIP_DEFLATED, ZipFile

import yaml

from tests.fixtures.example_catalogue.current_selection import (
    NIO_TYPE_IV,
    WISH_SERIES,
    current_app_ids,
)
from tests.fixtures.fast_chart_redraws.rendering import native_arguments
from tests.fixtures.fast_chart_redraws.startup import split_renderer_reports
from tests.fixtures.side_by_side import run_all
from tools.data.build_collection import entries_of, export_scan
from tools.testing.project_fixtures import fixture_project, live_case

ROOT = Path(__file__).resolve().parents[3]
ORACLE = json.loads(
    (ROOT / 'tests/fixtures/e04_t1/oracle.js')
    .read_text()
    .split('var frozen = ', 1)[1]
    .rstrip(';\n')
)
APP_IDS = tuple(current_app_ids())
XRAY_EXAMPLE = 'pd-xray-cwl_lam7o3-p021'
LIVE = json.loads(
    (ROOT / 'tests/fixtures/e04_t1/app_selection.js')
    .read_text(encoding='utf-8')
    .split('var live = ', 1)[1]
    .removesuffix(';\n')
)
PROJECTS = ORACLE['projects']
BY_ID = {project['id']: project for project in PROJECTS}
REGISTRY = yaml.safe_load(
    (ROOT / 'tests/fixtures/projects/projects.yml').read_text(encoding='utf-8')
)
VERIFICATION_IDS = {row['id'] for row in REGISTRY['projects'] if row.get('verification') is True}


def is_verification(project):
    return project['id'] not in APP_IDS and project['id'] in VERIFICATION_IDS


PREFIXES = {
    'app': 'test_every_example_opens_through_its_page_row',
    'verification': 'test_verification_directories_keep_their_independent_project_population',
    'retained': 'test_retained_fixture_directories_keep_their_independent_project_population',
}


def project_actor_case(identity):
    if identity in APP_IDS:
        kind = 'app'
    else:
        kind = 'verification' if identity in VERIFICATION_IDS else 'retained'
    return PREFIXES[kind] + ':' + identity


# The cases that open no single listed project, so no leaf check asks for them.
COMMON_CASES = [
    'test_examples_registry_is_complete',
    'test_directory_warning_is_forwarded_without_special_casing:committed-scan',
    'test_directory_warning_is_forwarded_without_special_casing:different-legacy-token',
    'test_bundled_xray_example_opens_by_real_input',
    'test_arbitrary_directory_keeps_legacy_type_inference',
]
PROJECT_CASES = (
    [project_actor_case(identity) for identity in APP_IDS]
    + [project_actor_case(project['id']) for project in PROJECTS if project['id'] not in APP_IDS]
    + COMMON_CASES
)


def project_cases_for_session(session):
    """Leaf checks run their own actors, the shared check the common ones, any other test all.

    All projects in one set-up take longer than a set-up may: each has its leaf check instead.
    """
    leaves = {
        'test_each_registered_example_executes_in_the_production_host': ('example_id', 'app'),
        'test_verification_directory_executes_in_the_production_host': (
            'example_id',
            'verification',
        ),
        'test_retained_fixture_directory_executes_in_the_production_host': (
            'example_id',
            'retained',
        ),
        'test_existing_project_receipts_cover_every_registered_example': ('example', 'registered'),
        'test_verification_directory_receipt_retains_every_original_project': (
            'example',
            'verification',
        ),
    }
    requested = set()
    for item in session.items:
        if 'existing_projects_run' not in item.fixturenames:
            continue
        if item.originalname == 'test_existing_projects_open_and_populate_pages':
            requested.update(COMMON_CASES)
            continue
        specification = leaves.get(item.originalname)
        if specification is None:
            return tuple(PROJECT_CASES)
        argument, kind = specification
        identity = item.callspec.params[argument]
        case = (
            project_actor_case(identity)
            if kind == 'registered'
            else PREFIXES[kind] + ':' + identity
        )
        assert case in PROJECT_CASES, (
            'A selected project actor must belong to the independently declared project inventory'
        )
        requested.add(case)
    return (
        tuple(case for case in PROJECT_CASES if case in requested)
        if requested
        else tuple(PROJECT_CASES)
    )


def project_collection(destination, cases, *, published=False):
    """Serve fixed projects by default through the collection transport in ADR-0068."""
    projects = destination / 'projects'
    projects.mkdir()
    (destination / 'data').mkdir()
    requested = {case.split(':', 1)[1] for case in cases if case.startswith(PREFIXES['app'] + ':')}
    if 'test_examples_registry_is_complete' in cases:
        requested.add(NIO_TYPE_IV)
    if 'test_bundled_xray_example_opens_by_real_input' in cases:
        requested.add(XRAY_EXAMPLE)
    for identity in (case for case in APP_IDS if case in requested):
        path = live_case(identity) / 'project' if published else fixture_project(identity)
        archive = projects / f'{identity}.zip'
        with ZipFile(archive, 'w', ZIP_DEFLATED) as zipped:
            for file in sorted(path.rglob('*')):
                if file.is_file():
                    zipped.write(file, Path(identity) / file.relative_to(path))
        # These scans keep their measured files linked to the collection.
        if identity in {WISH_SERIES, 'pd-xray-cwl_latp-bm01_scan'}:
            export_scan(path, destination, identity, {})
    (destination / 'index.json').write_text(
        json.dumps({'schema': 'edi-data-index/1', 'entries': entries_of(destination)}),
        encoding='utf-8',
    )
    return destination


def progress(session, cases):
    """Print each example, its seconds and how it ended, for the log of a cut job."""
    config = getattr(session, 'config', None)
    capture = config and config.pluginmanager.get_plugin('capturemanager')
    lock = Lock()
    # The first line starts below pytest's row of dots.
    begin = ['\n']

    def ended(number, seconds, how):
        name = cases[number].rsplit(':', 1)[-1]
        # Pytest would hold the line back until the whole set-up is over.
        with lock, capture.global_and_fixture_disabled() if capture else nullcontext():
            print(f'{begin.pop() if begin else ""}{name} {seconds:.0f} s, {how}', flush=True)

    return ended


EXISTING = ('tests/fixtures/app_cases/tst_e04_t1_projects.qml', 'E04T1ExistingProjects')


def run_project_cases(binary, reference, cases, collection, ended, actor=EXISTING):
    collection_url = collection.as_uri()
    environment = {
        **os.environ,
        'QT_QPA_PLATFORM': 'offscreen',
        'QT_QUICK_BACKEND': 'software',
        'EDI_ACCEPTANCE_REFERENCE': reference,
        'EDI_ONLINE_SOURCES': f'cod={collection_url};easydiffraction={collection_url}',
        'OMP_NUM_THREADS': '1',
        'OPENBLAS_NUM_THREADS': '1',
    }
    environment.pop('PYTEST_CURRENT_TEST', None)
    script, suite = str(ROOT / actor[0]), actor[1]
    commands = [[binary, '-input', script, f'{suite}::{case}', '-o', '-,txt'] for case in cases]
    # The cases run side by side, so each has its own cache and settings folder.
    environments = [
        environment
        | {
            'XDG_CACHE_HOME': str(collection / f'cache-{number}'),
            'XDG_CONFIG_HOME': str(collection / f'config-{number}'),
        }
        for number in range(len(cases))
    ]
    runs = run_all(commands, environments, 300, ended)
    for case, run in zip(cases, runs, strict=True):
        if isinstance(run, subprocess.TimeoutExpired):
            return run
        print(f'Project acceptance actor complete: {case}; status={run.returncode}', flush=True)
    whole = subprocess.CompletedProcess(
        args=[run.args for run in runs],
        returncode=next((run.returncode for run in runs if run.returncode), 0),
        stdout=''.join(run.stdout for run in runs),
        stderr=''.join(run.stderr for run in runs),
    )
    whole.cases = dict(zip(cases, runs, strict=True))
    return whole


def assert_case_passed(whole, case, suite=EXISTING[1]):
    """The case ran and passed, its program ended well and it wrote no unexpected warning."""
    run = whole.cases[case]
    name, _, identity = case.partition(':')
    assert f'PASS   : edi_app::{suite}::{name}({identity})' in run.stdout, (
        f'{case} passes its population checks in the app: {run.stdout}{run.stderr}'
    )
    assert run.returncode == 0, f'The program that ran {case} ends without an error: {run.stderr}'
    # Qt probes OpenGL before the software backend reports itself on stderr.
    fallback = (
        'QRhiGles2: Failed to create context\n'
        'edi: graphics: Software, software rendering (no GPU)\n'
    )
    if run.stderr in {fallback, 'QRhiGles2: Failed to create temporary context\n' + fallback}:
        return
    _, diagnostics = split_renderer_reports(run.stderr)
    assert not diagnostics, f'Opening {case} writes no unexpected warning: {diagnostics}'


@cache
def _projects_result(session, binary, reference, cases):
    binary = native_arguments([binary])[0]
    with TemporaryDirectory(prefix='edi-project-acceptance-') as scratch:
        # The expected values are read from the fixed copies, so the app opens those.
        collection = project_collection(Path(scratch), cases)
        return run_project_cases(binary, reference, cases, collection, progress(session, cases))


def run_projects(session, binary, reference):
    result = _projects_result(session, binary, reference, project_cases_for_session(session))
    if isinstance(result, subprocess.TimeoutExpired):
        raise result
    return result
