"""Run the project-page checks once per test session and selected case."""

import json
import os
import subprocess
from functools import cache
from pathlib import Path
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

import yaml

from tests.fixtures.example_catalogue.current_selection import (
    NIO_TYPE_IV,
    WISH_SERIES,
    current_app_ids,
)
from tests.fixtures.fast_chart_redraws.rendering import native_arguments
from tools.data.build_collection import entries_of, export_scan

ROOT = Path(__file__).resolve().parents[3]
ORACLE = json.loads(
    (ROOT / 'tests/fixtures/e04_t1/oracle.js')
    .read_text()
    .split('var frozen = ', 1)[1]
    .rstrip(';\n')
)
APP_IDS = tuple(current_app_ids())
LIVE = json.loads(
    (ROOT / 'tests/fixtures/e04_t1/app_selection.js')
    .read_text(encoding='utf-8')
    .split('var live = ', 1)[1]
    .removesuffix(';\n')
)
PROJECTS = [*ORACLE['projects'], *LIVE['projects']]
BY_ID = {project['id']: project for project in PROJECTS}
REGISTRY = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text(encoding='utf-8'))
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


PROJECT_CASES = (
    [project_actor_case(identity) for identity in APP_IDS]
    + [project_actor_case(project['id']) for project in PROJECTS if project['id'] not in APP_IDS]
    + [
        'test_examples_registry_is_complete',
        'test_directory_warning_is_forwarded_without_special_casing:committed-scan',
        'test_directory_warning_is_forwarded_without_special_casing:different-legacy-token',
        'test_bundled_xray_example_opens_by_real_input',
        'test_arbitrary_directory_keeps_legacy_type_inference',
    ]
)


def project_cases_for_session(session):
    """Leaf checks run their requested actors; aggregate or unknown consumers keep all."""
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


def project_collection(destination, cases):
    """Expose the checkout's projects through the collection transport in ADR-0068."""
    projects = destination / 'projects'
    projects.mkdir()
    (destination / 'data').mkdir()
    requested = {case.split(':', 1)[1] for case in cases if case.startswith(PREFIXES['app'] + ':')}
    if 'test_examples_registry_is_complete' in cases:
        requested.add(NIO_TYPE_IV)
    if 'test_bundled_xray_example_opens_by_real_input' in cases:
        requested.add('pd-xray-cwl_pbso4-lab')
    for identity in (case for case in APP_IDS if case in requested):
        path = ROOT / BY_ID[identity]['path']
        archive = projects / f'{identity}.zip'
        with ZipFile(archive, 'w', ZIP_DEFLATED) as zipped:
            for file in sorted(path.rglob('*')):
                if file.is_file():
                    zipped.write(file, Path(identity) / file.relative_to(path))
        # These scans keep their measured files linked to the published collection.
        if identity in {WISH_SERIES, 'pd-xray-cwl_latp-bm01_scan'}:
            export_scan(path, destination, identity, {})
    (destination / 'index.json').write_text(
        json.dumps({'schema': 'edi-data-index/1', 'entries': entries_of(destination)}),
        encoding='utf-8',
    )
    return destination


def _run_project_cases(binary, reference, cases, collection):
    collection_url = collection.as_uri()
    environment = {
        **os.environ,
        'QT_QPA_PLATFORM': 'offscreen',
        'QT_QUICK_BACKEND': 'software',
        'EDI_ACCEPTANCE_REFERENCE': reference,
        'EDI_ONLINE_SOURCES': f'cod={collection_url};easydiffraction={collection_url}',
        'XDG_CACHE_HOME': str(collection / 'cache'),
        'OMP_NUM_THREADS': '1',
        'OPENBLAS_NUM_THREADS': '1',
    }
    environment.pop('PYTEST_CURRENT_TEST', None)
    runs = []
    for case in cases:
        print('Project acceptance actor: ' + case, flush=True)
        try:
            result = subprocess.run(
                [
                    binary,
                    '-input',
                    str(ROOT / 'tests/unit/app/tst_e04_t1_projects.qml'),
                    'E04T1ExistingProjects::' + case,
                    '-o',
                    '-,txt',
                ],
                env=environment,
                capture_output=True,
                encoding='utf-8',
                errors='backslashreplace',
                timeout=300,
                check=False,
            )
        except subprocess.TimeoutExpired as error:
            return error
        print(f'Project acceptance actor complete: {case}; status={result.returncode}', flush=True)
        runs.append(result)
    return subprocess.CompletedProcess(
        args=[run.args for run in runs],
        returncode=next((run.returncode for run in runs if run.returncode), 0),
        stdout=''.join(run.stdout for run in runs),
        stderr=''.join(run.stderr for run in runs),
    )


@cache
def _projects_result(_session, binary, reference, cases):
    binary = native_arguments([binary])[0]
    with TemporaryDirectory(prefix='edi-project-acceptance-') as scratch:
        collection = project_collection(Path(scratch), cases)
        return _run_project_cases(binary, reference, cases, collection)


def run_projects(session, binary, reference):
    result = _projects_result(session, binary, reference, project_cases_for_session(session))
    if isinstance(result, subprocess.TimeoutExpired):
        raise result
    return result
