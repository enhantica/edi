"""Release routing and qualification against authored outcomes and scratch workflows."""

import copy
import importlib.util
import json
import re
import sys
from datetime import date
from pathlib import Path
from types import SimpleNamespace

import pytest
import yaml

from tests.fixtures.e09_t75_workflow import STORE_ACTION, active, ci_route
from tools.ci import qt_tier

ROOT = Path(__file__).resolve().parents[3]
CI = ROOT / 'tools/ci'
PIN = 'a4' * 20
PARENT = 'c3' * 20
LINUX = (
    'tests/system/app/test_instrument_banks_workflow_app.py'
    '::test_single_block_irf_chooser_reads_the_file_once'
)
WINDOWS = (
    'tests/system/py/test_in_place_publication.py'
    '::test_windows_calc_rolls_back_after_refused_second_document'
)
BROWSER = 'tests/system/py/test_survey_events.py::test_survey_event_windows_in_browser'
QT = 'SidebarDefaults::test_every_tab'
NATIVE = 'cpp::load_project'
REPORT = 'run_report.py'


def load(name, monkeypatch):
    file = CI / name
    assert file.is_file(), f'The candidate workflow must have a {name} gate'
    spec = importlib.util.spec_from_file_location(file.stem, file)
    module = importlib.util.module_from_spec(spec)
    monkeypatch.setitem(sys.modules, spec.name, module)
    monkeypatch.syspath_prepend(str(CI))
    spec.loader.exec_module(module)
    return module


def report(module, *, expected, parts, witnesses=(), previous=()):
    # Compare independently supplied build inventory with terminal records by part/attempt.
    return module.reconcile(
        head=PIN, expected=expected, parts=parts, witnesses=witnesses, previous=previous
    )


def case(nodeid, runner, part, applicable=None):
    return {'id': nodeid, 'platform': runner, 'part': part, 'applicable': applicable or [runner]}


def part(runner, name, attempt, *outcomes):
    return {'platform': runner, 'part': name, 'attempt': attempt, 'outcomes': list(outcomes)}


def outcome(nodeid, result='passed'):
    return {'id': nodeid, 'outcome': result, 'duration': 1.25, 'message': ''}


@pytest.mark.parametrize(
    'defect', ['no-windows', 'old-linux', 'wrong-browser', 'new-skip', 'none']
)
def test_report_requires_the_applicable_exact_commit_witness(monkeypatch, defect):
    module = load(REPORT, monkeypatch)
    expected = [
        case(LINUX, 'macOS', 'mac-full', ['Linux']),
        case(WINDOWS, 'Linux', 'linux-system', ['Windows']),
        case(BROWSER, 'Linux', 'linux-system', ['WebAssembly']),
    ]
    parts = [
        part('macOS', 'mac-full', 1, outcome(LINUX, 'skipped')),
        part('Linux', 'linux-system', 1, outcome(WINDOWS, 'skipped'), outcome(BROWSER, 'skipped')),
    ]
    witnesses = [
        {'head': PIN, 'platform': platform, **outcome(nodeid)}
        for platform, nodeid in [('Linux', LINUX), ('Windows', WINDOWS), ('WebAssembly', BROWSER)]
    ]
    previous = []
    if defect == 'no-windows':
        witnesses.pop(1)
    if defect == 'old-linux':
        witnesses[0]['head'] = PARENT
    if defect == 'wrong-browser':
        witnesses[2]['platform'] = 'Linux'
    if defect == 'new-skip':
        previous = [{'head': PARENT, 'platform': 'macOS', **outcome(LINUX)}]
    errors = report(module, expected=expected, parts=parts, witnesses=witnesses, previous=previous)
    required = {
        'no-windows': WINDOWS,
        'old-linux': LINUX,
        'wrong-browser': BROWSER,
        'new-skip': LINUX,
    }
    if defect == 'none':
        assert not errors, f'Explicit applicability may use a valid exact-commit witness: {errors}'
    else:
        assert required[defect] in repr(errors), (
            f'An invalid applicability witness must identify its test: {errors}'
        )


@pytest.mark.parametrize(
    'defect', ['missing-qt-row', 'missing-browser', 'cut', 'lost-part', 'duplicate', 'none']
)
def test_report_reconciles_build_inventory_against_newest_part_attempt(monkeypatch, defect):
    module = load(REPORT, monkeypatch)
    # SidebarDefaults.qml declares these tags in test_every_tab_data at the fork.
    tags = ('home', 'project', 'structure', 'experiment', 'analysis', 'report')
    rows = [f'{QT}:{tag}' for tag in tags]
    native = part('Linux', 'cpp', 1, outcome(NATIVE))
    old = part('Linux', 'qt', 1, *(outcome(row) for row in rows))
    latest = part('Linux', 'qt', 2, *(outcome(row) for row in rows))
    browser_rows = ('browser::open_project', 'browser::reopen_project')
    browser = part('WebAssembly', 'browser', 1, *(outcome(row) for row in browser_rows))
    expected = [
        case(NATIVE, 'Linux', 'cpp'),
        *(case(row, 'Linux', 'qt') for row in rows),
        *(case(row, 'WebAssembly', 'browser') for row in browser_rows),
    ]
    all_parts = [old, latest, browser, native]
    selected = {
        'missing-qt-row': rows[1],
        'missing-browser': browser_rows[1],
        'cut': rows[1],
        'lost-part': NATIVE,
        'duplicate': rows[0],
    }
    if defect == 'missing-qt-row':
        latest['outcomes'].pop(1)
    if defect == 'missing-browser':
        browser['outcomes'].pop()
    if defect == 'cut':
        latest['outcomes'][1].update(outcome='started', duration=None)
        latest['outcomes'][0].update(outcome='failed', message='custom file reader failed')
    if defect == 'lost-part':
        all_parts.remove(native)
    if defect == 'duplicate':
        latest['outcomes'].append(copy.deepcopy(latest['outcomes'][0]))
    errors = report(module, expected=expected, parts=all_parts)
    if defect == 'none':
        assert not errors, (
            f'The newest complete Qt attempt and older sibling jobs must pass: {errors}'
        )
    else:
        assert selected[defect] in repr(errors), (
            f'The report must identify the absent or ambiguous terminal outcome: {errors}'
        )
    if defect == 'cut':
        assert 'custom file reader failed' in repr(errors), (
            'A cut shard must retain the failure text for tests it finished'
        )


FAILED_AT = 'AssertionError tests/system/py/test_windows_files.py:12'


def known_red(nodeid, expires):
    """An entry of the list; `expires` is the TOML line that gives its date, or nothing."""
    return (
        f'[[test]]\nnodeid = "{nodeid}"\nowner = "Windows CI"\nreason = "File sharing fixture"\n'
        f'{expires}\nplatforms = ["Windows"]\nissue = "pending-fixture"\nerror = "{FAILED_AT}"\n'
    )


def listed_failure(reporter, nodeid):
    """Whether the reporter takes this test's failure, which looks as the entry says, as known."""
    reporter.errors[nodeid, 'call'] = FAILED_AT
    reporter.pytest_runtest_logreport(
        SimpleNamespace(nodeid=nodeid, failed=True, when='call', longrepr='file refusal')
    )
    return nodeid in reporter.known


@pytest.mark.parametrize('days', [0, 30, 31])
def test_known_red_expiry_uses_the_utc_candidate_limit(monkeypatch, tmp_path, days):
    reds = load('known_reds.py', monkeypatch)
    today = date(2026, 12, 17)
    expiry = date.fromordinal(today.toordinal() + days)
    later = date.fromordinal(today.toordinal() + 1)
    neighbour = WINDOWS + '_neighbour'
    entry = tmp_path / 'known-reds.toml'
    entry.write_text(
        known_red(WINDOWS, f'expires = {expiry}') + known_red(neighbour, f'expires = {later}'),
        encoding='utf-8',
    )
    if days == 31:
        with pytest.raises(ValueError, match='expir'):
            reds.read(entry, today=today)
        return
    monkeypatch.delenv('GITHUB_JOB', raising=False)
    known = reds.read(entry, today=today)
    monkeypatch.setenv('RUNNER_OS', 'Linux')
    assert not listed_failure(reds.for_runner(known), WINDOWS), (
        'A known red for Windows cannot excuse a Linux outcome'
    )
    monkeypatch.setenv('RUNNER_OS', 'Windows')
    reporter = reds.for_runner(known)
    assert not reporter.matches(
        SimpleNamespace(nodeid=WINDOWS, failed=True, when='collect', longrepr='no tests')
    ), 'A recorded known red cannot excuse collection failure'
    assert listed_failure(reporter, neighbour), (
        'An entry still in force holds, whatever became of the entry beside it'
    )
    assert reporter.known_only(), 'A run with listed failures alone is a known one'
    assert listed_failure(reporter, WINDOWS) == (days > 0), (
        'An entry excuses its own test until its expiry date and no longer'
    )
    assert reporter.known_only() == (days > 0), 'The test of an expired entry turns its run red'
    before = date.fromordinal(expiry.toordinal() - 1)
    assert WINDOWS in reds.read(entry, today=before), 'An entry holds through the day before'


@pytest.mark.parametrize(
    'expires',
    ['', 'expires = "2026-12-20"', 'expires = 2026-12-20T00:00:00Z', 'expires = 20261220'],
    ids=['absent', 'text', 'time', 'number'],
)
@pytest.mark.parametrize('beside', ['active', 'expired'])
def test_known_red_without_a_usable_date_refuses_the_list(monkeypatch, tmp_path, expires, beside):
    reds = load('known_reds.py', monkeypatch)
    today = date(2026, 12, 17)
    entry = tmp_path / 'known-reds.toml'
    other = known_red(
        WINDOWS + '_neighbour',
        'expires = ' + {'active': '2026-12-18', 'expired': '2026-12-17'}[beside],
    )
    entry.write_text(other + known_red(WINDOWS, 'expires = 2026-12-20'), encoding='utf-8')
    assert WINDOWS in reds.read(entry, today=today), 'The control with a date is accepted'
    entry.write_text(other + known_red(WINDOWS, expires), encoding='utf-8')
    with pytest.raises(ValueError, match='expir'):
        reds.read(entry, today=today)


def workflows():
    contents = {
        file.name: file.read_text(encoding='utf-8')
        for file in sorted((ROOT / '.github/workflows').glob('*.yml'))
    }
    return contents, {name: yaml.safe_load(body) for name, body in contents.items()}


def test_sdk_recipe_never_compiles_in_consumer_routes():
    contents, _ = workflows()
    for workflow in ('ci.yml', 'installers.yml', 'pages.yml', 'coverage.yml'):
        assert re.search(r'crysta[-_]sdk', contents[workflow], re.IGNORECASE), (
            f'{workflow} must retain the crysta SDK through its consumer route'
        )
        assert not re.search(
            r'uses:\s*\./\.github/workflows/crysta(?:-sdk)?\.yml', contents[workflow]
        ), f'{workflow} may retrieve the SDK but may no longer run an SDK or crysta producer'
    other_producers = [
        name
        for name, body in contents.items()
        if name != 'crysta-pin.yml'
        and re.search(r'uses:\s*\./\.github/workflows/crysta(?:-sdk)?\.yml', body)
    ]
    assert not other_producers, (
        f'Only the interim pin route may call an SDK producer: {other_producers}'
    )


def test_native_consumer_understands_the_browser_and_sanitizer_archive_names(monkeypatch):
    sdk = load('crysta_sdk.py', monkeypatch)
    for platform in ['wasm32', 'linux-64-tsan']:
        assert platform in sdk.PLATFORMS, (
            f'The SDK consumer must validate {platform} independently'
        )
        assert sdk.archive_name(PIN, platform) != sdk.archive_name(PIN, 'linux-64'), (
            'An ordinary Linux archive must not stand in for the browser or sanitizer SDK'
        )


def test_pr_cache_save_is_guarded_on_each_cache_writer():
    _, trees = workflows()
    saves = [
        (workflow, job_id, job, step)
        for workflow, tree in trees.items()
        for job_id, job in tree['jobs'].items()
        for step in job.get('steps', ())
        if step.get('uses', '').startswith(('actions/cache/save@', 'actions/cache@'))
        or (step.get('uses') == STORE_ACTION and step.get('with', {}).get('key'))
    ]
    assert saves, 'The workflows must still populate compiler caches on trusted dev runs'
    for workflow, job_id, job, step in saves:
        outputs = {(item['id'], 'outcome'): 'success' for item in job['steps'] if 'id' in item} | {
            ('wasm-cache', 'toolchain-hit'): 'false',
            ('warm-cache', 'cache-hit'): 'false',
            ('cache', 'cache-hit'): 'false',
            ('have', 'sdk'): 'false',
            ('shard', 'app_tiers'): 'true',
        }
        inputs = {'inputs.diagnostic': False, 'needs.plan.outputs.skip': 'false'}
        name = f'{workflow} / {job_id} / {step.get("name", step.get("uses"))}'
        for event, ref, writes in (
            ('push', 'refs/heads/dev', True),
            ('workflow_dispatch', 'refs/heads/dev', True),
            ('pull_request', 'refs/pull/42/merge', False),
            ('pull_request', 'refs/heads/dev', False),
            ('push', 'refs/heads/main', False),
            ('schedule', 'refs/heads/main', False),
            ('workflow_dispatch', 'refs/heads/probe', False),
            ('push', 'refs/tags/dev', False),
        ):
            assert active(step, event, ref=ref, outputs=outputs, bindings=inputs) == writes, (
                f'{name} must save only on a trusted dev run with a ready cache'
            )


@pytest.mark.parametrize('change', ['rename-job', 'rename-step', 'new-condition', 'absent-part'])
def test_base_contract_detects_an_unexecuted_candidate_route(monkeypatch, change):
    shape = load('ci_shape.py', monkeypatch)
    # Candidate-only Windows and the interim SDK producer are never proved by a fast Linux PR.
    windows = 'test · Windows'
    sdk = 'SDK · Linux'
    windows_step = 'Run Windows tests'
    expected = {
        'workflows': {
            'ci.yml': {windows: {'if': [[]], 'steps': {windows_step: {}}}},
            'crysta-pin.yml': {sdk: {'if': [[]], 'steps': {'Qualify Linux SDK': {}}}},
        },
        'routes': {
            'candidate': {'workflow': 'ci.yml', 'jobs': [windows]},
            'crysta pin': {'workflow': 'crysta-pin.yml', 'jobs': [sdk]},
        },
        'other_workflows': [],
    }
    head = {
        'ci.yml': {
            'jobs': {
                'windows-one': {
                    'name': 'test · Windows · 1/2',
                    'steps': [{'name': windows_step, 'run': 'pytest group-one'}],
                },
                'windows-two': {
                    'name': 'test · Windows · 2/2',
                    'steps': [{'name': windows_step, 'run': 'pytest group-two'}],
                },
            }
        },
        'crysta-pin.yml': {
            'jobs': {
                'sdk': {
                    'name': 'SDK · Linux',
                    'steps': [{'name': 'Qualify Linux SDK', 'run': 'ctest'}],
                },
            }
        },
    }
    contract = getattr(shape, 'contract_problems', None)
    assert callable(contract), (
        'The workflow checker must compare candidate shape to a base contract'
    )
    assert not contract(expected, expected, head), 'The known matching scratch workflows must pass'
    own = copy.deepcopy(expected)
    jobs = head['ci.yml']['jobs']
    diagnostic = 'Windows'
    if change == 'rename-job':
        head['crysta-pin.yml']['jobs']['sdk']['name'] = 'SDK · Ubuntu'
        del own['workflows']['crysta-pin.yml'][sdk]
        own['routes']['crysta pin']['jobs'].clear()
        diagnostic = 'SDK'
    if change == 'rename-step':
        jobs['windows-one']['steps'][0]['name'] = 'Convenience tests'
        del own['workflows']['ci.yml'][windows]['steps'][windows_step]
    if change == 'new-condition':
        jobs['windows-one']['steps'][0]['if'] = '${{ false }}'
    if change == 'absent-part':
        del jobs['windows-two']
    scratch = {route: yaml.safe_load(yaml.safe_dump(document)) for route, document in head.items()}
    assert diagnostic in repr(contract(expected, own, scratch)), (
        'The base contract must identify the broken route even if the head drops its own entry'
    )


def test_candidate_does_not_inherit_the_full_nightly_workflow_schedule(monkeypatch):
    platform = 'macos-platform'
    groups = json.loads((ROOT / 'tests/test-groups.json').read_text(encoding='utf-8'))['groups']
    cohort = groups[platform]['paths']
    assert len(set(cohort)) == len(cohort) and all((ROOT / name).is_file() for name in cohort), (
        'The candidate names each existing macOS platform file exactly once'
    )
    monkeypatch.delenv('EDI_APP_GROUP', raising=False)
    full_qt = {path.relative_to(ROOT).as_posix() for path in qt_tier.cases()}
    monkeypatch.setenv('EDI_APP_GROUP', platform)
    candidate_qt = {path.relative_to(ROOT).as_posix() for path in qt_tier.cases()}
    assert candidate_qt == {path for path in cohort if path.endswith('.qml')} < full_qt, (
        'Candidate Qt uses the named cohort and full macOS includes the remaining Qt files'
    )
    full_python = {
        path.relative_to(ROOT).as_posix()
        for tier in ('integration', 'system')
        for path in (ROOT / 'tests' / tier / 'app').glob('test_*.py')
    }
    candidate_python = {path for path in qt_tier.group_paths() if path.endswith('.py')}
    assert candidate_python == {path for path in cohort if path.endswith('.py')} < full_python, (
        'Candidate pytest uses the named cohort and full macOS includes the remaining app files'
    )
    workflow = yaml.safe_load((ROOT / '.github/workflows/ci.yml').read_text(encoding='utf-8'))
    jobs = workflow['jobs']
    event = 'workflow_dispatch'
    candidate = ci_route(jobs, event, bindings={'inputs.release': True})
    full = ci_route(jobs, event, bindings={'inputs.macos_full': True})
    for name in ('system-macos', 'cif-macos'):
        assert not active(jobs[name], event, **candidate) and active(jobs[name], event, **full), (
            f'{name} runs on the separate macOS full route only'
        )
    assert active(jobs['system'], event, **candidate), (
        'The release candidate runs Linux system tests'
    )
    assert not active(jobs['system'], event, **full), 'The weekly macOS run leaves Linux work idle'
    for route, cadence in ((candidate, 'platform'), (full, 'push')):
        assert active(jobs['test-macos'], event, **route), 'Both routes test macOS'
        assert route['bindings']['needs.changes.outputs.macos_cadence'] == cadence, (
            'Only the macOS full run selects the broad macOS test route'
        )


@pytest.mark.parametrize(
    'bad', ['producer-old', 'wrong-project', 'missing-mode', 'no-producer', 'none']
)
def test_live_assistant_receipt_requires_producer_record_and_both_modes(monkeypatch, bad):
    lesson_path = ROOT / 'tools/docs/lesson_release.py'
    monkeypatch.syspath_prepend(str(lesson_path.parent))
    spec = importlib.util.spec_from_file_location('lesson_release', lesson_path)
    lesson = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(lesson)
    # assistant_intake.CASES and app/tools/assistant_matrix.cpp name this case and record format.
    current = {'case': 'cosio-d20', 'project': 'intake-cosio-d20'}
    expected = {'examples': [], 'intake': [current]}
    witnesses = [
        {
            'case': current['case'],
            'show_actions': mode,
            'result': 'pass',
            'record': {'edi_revision': PIN, 'project': current['project'], 'show_actions': mode},
            'log_sha256': 'ad' * 32,
        }
        for mode in (False, True)
    ]
    if bad == 'producer-old':
        witnesses[0]['record']['edi_revision'] = PARENT
    if bad == 'wrong-project':
        witnesses[1]['record']['project'] = 'another.edi'
    if bad == 'missing-mode':
        witnesses.pop()
    if bad == 'no-producer':
        del witnesses[0]['record']
    validate = getattr(lesson, 'assistant_receipt_problems', None)
    assert callable(validate), (
        'The lesson release guard must validate the live assistant witnesses'
    )
    problems = validate(PIN, expected, witnesses)
    assert bool(problems) == (bad != 'none'), (
        f'The exact input needs its assistant producer record: {problems}'
    )
