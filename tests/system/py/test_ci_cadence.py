"""The reshaped cadence retains the independently shipped platform execution policy."""

from __future__ import annotations

import ast
import copy
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tomllib
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from datetime import UTC, datetime, timedelta
from functools import cache
from operator import itemgetter
from pathlib import Path

import pytest
import yaml

from tests.fixtures.ci_cadence.identity_migrations import (
    AFTER_26_20,
    BEFORE_26_20,
    MIGRATIONS,
    PUBLIC_BOOTSTRAP_INPUTS,
    PUBLIC_BOOTSTRAP_REPLACEMENTS,
    SCAN_DELIVERY_NODES,
    SDK_SCRATCH_MIGRATIONS,
)
from tests.fixtures.ci_cadence.inventory import cpp_cases, identity
from tests.fixtures.ci_cadence.linux_changes import (
    APP_BUILD,
    CHANGES,
    FAST_BUILD_STEPS,
    FAST_JOBS,
    LINUX_STEP_LIMITS,
    OWN_STEPS,
    TWO_THREADS,
)
from tests.fixtures.e09_t75_workflow import active, ci_route, expression_value
from tests.fixtures.native_process import environment_bash
from tests.integration.py.ci_runner_contract import self_hosted_runners
from tests.system.py.ci_execution_contract import (
    contexts,
    prerequisites_ready,
    render,
    run_settings,
    task_commands,
    value,
)
from tests.system.py.ci_script_execution import observe, retains_work
from tests.system.py.ci_shipped_cadence import (
    cadence_errors,
    invoke_step,
    linux_closure_errors,
    linux_gate_errors,
    linux_steps,
    named_script_change,
    named_task_change,
    step_errors,
    steps_by_job,
    suite_steps,
    system_job_budget_errors,
)

ROOT = Path(__file__).resolve().parents[3]
BASE = json.loads((ROOT / 'tests/fixtures/ci_cadence/baseline.json').read_text())
POLICY = ROOT / 'tests/test-groups.json'
EXPECTED = json.loads((ROOT / 'tests/fixtures/ci_cadence/policy.json').read_text())


def document(path):
    return yaml.safe_load(path.read_text())


SHIPPED = json.loads((ROOT / 'tests/fixtures/ci_cadence/shipped-policy.json').read_text())


@cache
def collected():
    # Before: the runtime table alone. The C++ cases left it on 16 November 2026 but stayed in
    # their files, so the files of the accepted C++ cases are read as well.
    listed = [
        identity(line.split('\t', 1)[1])
        for line in (ROOT / 'tests/per-pr-runtimes.tsv').read_text().splitlines()
        if line and not line.startswith('#')
    ]
    declared = set()
    for path in {node.split('::')[0] for node in SHIPPED['nodes'] if '.cpp::' in node}:
        if (ROOT / path).is_file():
            declared |= cpp_cases(path, (ROOT / path).read_text(encoding='utf-8'))
    return tuple(listed + sorted(declared - set(listed)))


def nodes():
    return list(collected())


def expand(group, inventory):
    selected = []
    for tier in group.get('tiers', []):
        selected.extend(
            node
            for node in inventory
            if node.split('::')[0].startswith('tests/' + tier.rstrip('/') + '/')
        )
    selected.extend(group.get('nodes', []))
    return selected


def selection_errors(group, inventory, required):
    selected = expand(group, inventory)
    errors = []
    if not selected:
        errors.append('empty')
    if len(selected) != len(set(selected)):
        errors.append('duplicate')
    if set(selected) - set(inventory):
        errors.append('unknown')
    if set(required) - set(selected):
        errors.append('omitted')
    return errors


def context(event, row=None):
    # Independently planted context for consumer controls; production reads use contexts(workflow).
    row = row or {}
    workflow = {
        'on': {event: [{'cron': '0 3 * * *'}] if event == 'schedule' else None},
        'jobs': {
            'control': {
                'runs-on': row.get('runner', 'ubuntu-latest'),
                'strategy': {'matrix': {'include': [row]}},
            }
        },
    }
    return next(contexts(workflow, event, 'slot-a' if event == 'pull_request' else 'main'))[2]


def expression(condition, ctx):
    return bool(value(condition, ctx))


def rendered(source, ctx):
    return render(source, ctx)


def gate_workflow(workflow):
    ignored = ('performance', 'wheels', 'publish', 'cli-native')
    return {
        **workflow,
        'jobs': {
            key: job
            for key, job in workflow['jobs'].items()
            if not job.get('name', key).startswith(ignored)
        },
    }


def jobs(workflow, event, platform):
    return {
        name: (job, ctx)
        for name, job, ctx, _actual_platform in contexts(gate_workflow(workflow), event)
        if ctx.get('matrix.platform') in {None, platform} and expression(job.get('if'), ctx)
    }


def command_text(script):
    return '\n'.join(
        line.strip()
        for line in script.splitlines()
        if line.strip() and not line.lstrip().startswith('#')
    )


@pytest.mark.parametrize('damage', ['omitted', 'duplicate', 'empty', 'unknown'])
def test_selection_auditor_reaches_each_inventory_escape(damage):
    inventory = [
        'tests/unit/py/test_pin.py::test_arm64',
        'tests/system/py/test_scan.py::test_full_scan',
    ]
    good = {'nodes': list(inventory)}
    assert not selection_errors(good, inventory, inventory), (
        'CI policy: a complete independently planted identity list is admitted'
    )
    bad = copy.deepcopy(good)
    if damage == 'omitted':
        bad['nodes'].pop()
    elif damage == 'duplicate':
        bad['nodes'].append(inventory[0])
    elif damage == 'empty':
        bad['nodes'].clear()
    else:
        bad['nodes'][0] = 'tests/unit/py/test_pin.py::invented'
    assert damage in selection_errors(bad, inventory, inventory), (
        'CI policy: each inventory escape reaches and fails its matching property'
    )


def nonexecution_identity(dump):
    tree = ast.parse(dump, mode='eval')
    outer = tree.body
    if (
        isinstance(outer, ast.Call)
        and isinstance(outer.func, ast.Name)
        and outer.func.id == 'Call'
    ):
        fields = {item.arg: item.value for item in outer.keywords}
        reference = ast.parse(
            "Attribute(value=Name(id='pytest', ctx=Load()), attr='skip', ctx=Load())", mode='eval'
        ).body
        if 'func' in fields and ast.dump(fields['func']) == ast.dump(reference):
            args = fields.get('args')
            if isinstance(args, ast.List) and args.elts:
                # Only the first reason argument changes; extra args and all keywords stay intact.
                args.elts[0] = ast.parse("Constant(value='<diagnostic reason>')", mode='eval').body
    return ast.unparse(tree)


@pytest.mark.parametrize('damage', ['reason', 'extra-skip', 'skipif-condition', 'xfail-condition'])
def test_nonexecution_check_ignores_only_skip_reason_text(damage):
    source = "pytest.skip('missing corpus')"
    actual = (
        "pytest.skip('corpus not installed')"
        if damage == 'reason'
        else (
            source + "\npytest.skip('added skip')"
            if damage == 'extra-skip'
            else 'pytest.mark.skipif(True, reason="missing corpus")'
            if damage == 'skipif-condition'
            else 'pytest.mark.xfail(True, reason="missing corpus")'
        )
    )

    def identities(text):
        return Counter(
            nonexecution_identity(ast.dump(node, include_attributes=False, show_empty=True))
            for node in ast.walk(ast.parse(text))
            if isinstance(node, ast.Call)
        )

    assert bool(identities(actual) - identities(source)) is (damage != 'reason'), (
        'CI policy: skip reason text may change; added paths and skip/xfail conditions refuse'
    )


@pytest.mark.parametrize(
    'damage', ['positional-flag', 'keyword-flag', 'argument-count', 'missing-reason']
)
def test_skip_reason_normalization_preserves_argument_shape_and_module_flags(damage):
    source = (
        "pytest.skip('old reason', False)"
        if damage == 'positional-flag'
        else (
            "pytest.skip('old reason', allow_module_level=False)"
            if damage == 'keyword-flag'
            else "pytest.skip('old reason')"
        )
    )
    changed_reason = source.replace('old reason', 'new reason')

    def identity(code):
        return nonexecution_identity(ast.dump(ast.parse(code).body[0].value, show_empty=True))

    assert identity(source) == identity(changed_reason), (
        'CI policy: changing only a direct skip reason preserves its invocation identity'
    )
    damaged = (
        changed_reason.replace('False', 'True')
        if damage in {'positional-flag', 'keyword-flag'}
        else (
            "pytest.skip('new reason', False)" if damage == 'argument-count' else 'pytest.skip()'
        )
    )
    assert identity(source) != identity(damaged), (
        'CI policy: diagnostic reason normalization preserves module-skip flags and argument shape'
    )


@pytest.mark.parametrize('event', ['pull_request', 'push'])
def test_cadence_eligibility_and_rendering_use_the_actions_model(event):
    ctx = context(event, {'platform': 'macOS'})
    assert expression('github.event.pull_request.head.repo.fork == false', ctx), (
        'CI policy: cadence selection admits the existing fork guard on PR and non-PR events'
    )
    assert rendered("${{ 'true' }}", ctx) == 'true', (
        'CI policy: cadence rendering preserves an Actions string literal'
    )
    assert expression("github.event_name == '" + event.upper() + "'", ctx), (
        'CI policy: cadence eligibility uses Actions case-insensitive comparison semantics'
    )
    repository_guard = "github.repository == 'enhantica/edi'"
    assert expression(repository_guard, ctx) and not expression(
        repository_guard, ctx | {'github.repository': 'outside/edi'}
    ), 'CI policy: only the canonical repository passes the repository guard'
    assert expression("startsWith(github.ref, 'REFS/')", ctx), (
        'CI policy: branch-prefix matching is case-insensitive'
    )
    assert expression("""contains(fromJSON('["1/7", "apart"]'), 'APART')""", ctx), (
        'CI policy: static shard membership reads the actual JSON array'
    )


NONEXECUTION_FUNCTIONS = {
    'pytest.skip',
    'pytest.xfail',
    'pytest.mark.skip',
    'pytest.mark.skipif',
    'pytest.mark.xfail',
}
NONEXECUTION_DUMPS = {
    ast.dump(ast.parse(name, mode='eval').body) for name in NONEXECUTION_FUNCTIONS
}


def frozen_nonexecution(path):
    for item in BASE['nonexecution'].get(path, []):
        outer = ast.parse(item, mode='eval').body
        function = next(field.value for field in outer.keywords if field.arg == 'func')
        if ast.unparse(function) in NONEXECUTION_DUMPS:
            yield nonexecution_identity(item)


# New tests, never a moved one, that cannot run everywhere. Each is excluded by its own name.
NEW_CONDITIONAL_TESTS = {
    # The browser build is there only in the job that makes it.
    'tests/system/py/test_e04_t11_wasm_fit.py': {
        'test_catalogue_wasm_continuation_matches_current_native_work'
    },
    # One needs an affinity mask of the Linux scheduler, the other eight cores.
    'tests/system/py/test_scan_app_execution.py': {
        'test_cores_choices_and_auto_follow_a_restricted_mask',
        'test_app_parallel_fits_matches_the_main_batch_route',
    },
}


def without_new_conditional_tests(source, tree):
    new = NEW_CONDITIONAL_TESTS.get(source, set())
    known = [node.split('::')[1].split('[')[0] for node in BASE['nodes'] if '::' in node]
    known += [node.split('::')[1].split('[')[0] for node in migrated_inventory(BASE['nodes'])]
    assert not new & set(known), 'Only a test that no frozen test became may name a condition'
    found = [item for item in tree.body if getattr(item, 'name', None) in new]
    assert {item.name for item in found} == new, 'Each named new test is still in its file'
    tree.body = [item for item in tree.body if item not in found]
    return tree


FROZEN_SOURCES = sorted({node.split('::')[0] for node in BASE['nodes'] if '.py::' in node})
SOURCE_BATCHES = [
    FROZEN_SOURCES[start : start + 20] for start in range(0, len(FROZEN_SOURCES), 20)
]


@pytest.mark.parametrize(
    'paths', SOURCE_BATCHES, ids=[f'batch-{i}' for i in range(len(SOURCE_BATCHES))]
)
def test_moved_tests_gain_no_skip_or_xfail(paths):
    for path in paths:
        sources = {path}
        if not (ROOT / path).is_file():
            # Before: each name needed a successor. After: a name that release 26.20 had already
            # dropped is listed in names-gone-in-26.20.txt instead.
            original = {node for node in BASE['nodes'] if node.startswith(path + '::')}
            original -= set(SHIPPED['gone'])
            assert original <= MIGRATIONS.keys(), (
                f'CI policy: every case in an absent test source needs a successor: {path}'
            )
            successors = set(migrated_inventory(original))
            assert successors <= set(nodes()), (
                f'CI policy: every successor must be in the collected inventory: {path}'
            )
            sources = {node.split('::')[0] for node in successors}
        for source in sorted(sources):
            file = ROOT / source
            assert file.is_file(), (
                f'CI policy: a moved Python test source remains available to collect: {source}'
            )
            tree = without_new_conditional_tests(source, ast.parse(file.read_text()))
            calls = Counter(
                nonexecution_identity(ast.dump(node, include_attributes=False, show_empty=True))
                for node in ast.walk(tree)
                if isinstance(node, ast.Call) and ast.unparse(node.func) in NONEXECUTION_FUNCTIONS
            )
            added = calls - Counter(frozen_nonexecution(source))
            assert not added, (
                f'CI policy: moving tests does not add skips or expected failures to {source}: '
                f'{added}'
            )


def test_regular_macos_keeps_native_build_and_sdk_qualification():
    current = document(ROOT / '.github/workflows/ci.yml')['jobs']
    native = current['native-macos']
    app = current['build-macos']
    shard = current['test-macos']
    assert [job['name'] for job in (native, app, shard)] == [
        'native · macOS',
        'build · macOS',
        'test · macOS · ${{ matrix.shard }}',
    ], 'The macOS native, app and test jobs retain distinct published names'
    for job in (native, app, shard):
        assert self_hosted_runners(job) == [['github-hosted', 'macOS', 'ARM64']], (
            'The native build, app and consumer run on macOS ARM64'
        )
        assert not job.get('continue-on-error'), 'Every macOS qualification job retains reds'
    assert all(
        'crysta-sdk' in job['needs']
        and any(step.get('uses') == './.github/actions/crysta-sdk' for step in job['steps'])
        for job in (native, app)
    ), 'Both macOS builds must wait for and consume the qualified SDK'
    steps = {step.get('name'): step for step in native['steps']}
    build = steps['Build the native code once (core-build, then edi_tests in the same tree)']
    assert command_text(build['run']) == 'pixi run core-build' and set(
        build['env']['EDI_CORE_TARGETS'].split()
    ) == {'edi_tests', 'edi_integration_tests'}, (
        'The native producer builds the core and both native test binaries'
    )
    app_steps = [step.get('name') for step in app['steps']]
    assert app_steps.index("Wait for this platform's native build") < app_steps.index(
        "Restore this run's native build"
    ), 'The app hands on the same-run native artifact only after its producer completes'
    consumer = next(
        step for step in shard['steps'] if step.get('name') == 'The crysta consumer proof'
    )
    assert (
        'build-macos' in shard['needs']
        and command_text(consumer['run']) == 'pixi run crysta-consumer'
    ), 'The macOS test shard runs the consumer proof after the app producer'
    for inputs in (
        {'inputs.scheduled': True},
        {'inputs.macos_full': True},
        {'inputs.release': True},
    ):
        route = ci_route(current, 'workflow_dispatch', bindings=inputs)
        assert all(active(job, 'workflow_dispatch', **route) for job in (native, app, shard)), (
            'The nightly, weekly and release all run the macOS qualification chain'
        )
        for state in ('success', 'failure', 'skipped'):
            assert active(
                consumer,
                'workflow_dispatch',
                **route,
                outputs={('shard', 'consumer'): 'true', ('build', 'outcome'): state},
            ) == (state == 'success'), 'The consumer gate tests only the restored successful build'


def execution_source_matches(path, baseline, actual):
    if actual == baseline:
        return True
    accepted = json.loads(
        (ROOT / 'tests/fixtures/ci_cadence/accepted-main-sdk-source.json').read_text()
    )
    if path != accepted['path']:
        return False
    # Only the reviewed main-line token function may differ; all qualification code stays frozen.

    def without_token(source):
        nodes = [
            node
            for node in ast.parse(source).body
            if isinstance(node, ast.FunctionDef) and node.name == 'token'
        ]
        if len(nodes) != 1:
            return None
        node = nodes[0]
        lines = source.splitlines(keepends=True)
        return ''.join(
            lines[: node.lineno - 1] + ['<accepted token function>\n'] + lines[node.end_lineno :]
        )

    return actual == accepted['source'] and without_token(actual) == without_token(baseline)


@pytest.mark.parametrize(
    'damage',
    ['unchanged', 'accepted-token', 'changed-pin', 'changed-sdk-output', 'no-qualification'],
)
def test_main_sdk_token_adaptation_preserves_the_frozen_qualification_closure(damage):
    path = 'tools/ci/crysta_sdk.py'
    baseline = BASE['execution_sources'][path]
    accepted = json.loads(
        (ROOT / 'tests/fixtures/ci_cadence/accepted-main-sdk-source.json').read_text()
    )
    source = baseline if damage == 'unchanged' else accepted['source']
    if damage == 'changed-pin':
        source = source.replace('return tag, digest', "return tag, 'unchecked'")
    elif damage == 'changed-sdk-output':
        source = source.replace('print(home)', "print('unqualified SDK')")
    elif damage == 'no-qualification':
        source = source.replace('def pin(', 'def unqualified_pin(')
    assert execution_source_matches(path, baseline, source) is (
        damage in {'unchanged', 'accepted-token'}
    ), 'CI policy: only the reviewed main token fallback can extend the frozen SDK closure'


def scale_semantics(source):
    body = ast.parse(source).body
    if (
        body
        and isinstance(body[0], ast.Expr)
        and isinstance(body[0].value, ast.Constant)
        and isinstance(body[0].value.value, str)
    ):
        body = body[1:]
    return [ast.dump(node, include_attributes=False) for node in body]


def test_deferred_scale_assertions_and_regular_small_scan_are_preserved():
    source = BASE['scale_source']
    assert hashlib.sha256(source.encode()).hexdigest() == BASE['scale_sha256'], (
        'CI policy: scale assertion and fixture reference remains the independently frozen source'
    )
    target = ROOT / 'tests/deferred/py/scan_scale.py'
    assert target.is_file(), (
        'reshaped scope retains deferred scale outside its remaining deliverables'
    )
    assert scale_semantics(target.read_text()) == scale_semantics(source), (
        'deferred scale cases preserve every original assertion, fixture and limit'
    )
    scan_tests = 'tests/system/py/test_scan_app_execution.py::'
    small = {node for node in BASE['nodes'] if node.startswith(scan_tests)}
    # The scan still exercises the mode selector, which now permits Joint.
    small.remove(scan_tests + 'test_joint_mode_cannot_be_selected_in_a_scan_project')
    small.add(scan_tests + 'test_joint_can_be_selected_in_a_scan_project')
    # A dataset's own fit no longer makes it the scan's template; the successors are named.
    small = set(migrated_inventory(small))
    assert small, (
        'CI policy: frozen regular small-scan identities form a nonempty independent cohort'
    )
    groups = json.loads(POLICY.read_text())['groups']
    for group in ('quick', 'full'):
        assert small <= set(expand(groups[group], nodes())), (
            'CI policy: both regular Linux entry points retain every frozen small-scan identity'
        )


@pytest.mark.parametrize(
    'damage', ['no-op', 'assertion', 'limit', 'fixture', 'skip', 'missing-case']
)
def test_scale_semantics_gate_rejects_weakened_bodies_and_limits(damage):
    source = BASE['scale_source']
    assert scale_semantics(source) == scale_semantics(
        '"""changed prose only"""\n' + ast.unparse(ast.parse(source).body[1:])
    ), 'CI policy: scale preservation compares executable source independently of prose'
    tree = ast.parse(source)
    cases = [
        n
        for n in tree.body
        if isinstance(n, (ast.FunctionDef, ast.AsyncFunctionDef)) and n.name.startswith('test_')
    ]
    case = cases[0]
    if damage == 'no-op':
        case.body = [ast.Pass()]
    elif damage == 'assertion':
        assertion = next(n for n in ast.walk(case) if isinstance(n, ast.Assert))
        assertion.test = ast.Constant(True)
    elif damage == 'limit':
        number = next(
            n
            for n in ast.walk(tree)
            if isinstance(n, ast.Constant)
            and isinstance(n.value, (int, float))
            and not isinstance(n.value, bool)
        )
        number.value *= 2
    elif damage == 'fixture':
        fixture = next(
            n
            for n in tree.body
            if isinstance(n, ast.FunctionDef) and not n.name.startswith('test_')
        )
        fixture.body = [ast.Return(ast.Constant(None))]
    elif damage == 'skip':
        case.decorator_list.append(
            ast.Attribute(
                ast.Attribute(ast.Name('pytest', ast.Load()), 'mark', ast.Load()),
                'skip',
                ast.Load(),
            )
        )
    else:
        tree.body.remove(case)
    altered = ast.unparse(ast.fix_missing_locations(tree))
    assert scale_semantics(altered) != scale_semantics(source), (
        'CI policy: body, assertion, limit, fixture and skip mutations refuse'
    )


def migrated_inventory(inventory):
    return [successor for node in inventory for successor in MIGRATIONS.get(node, [node])]


def test_inventory_migrations_name_frozen_witnesses_and_available_successors():
    assert set(MIGRATIONS) <= set(SHIPPED['nodes']), (
        'Inventory migrations name only identities in the independently shipped snapshot'
    )
    successors = [node for replacement in MIGRATIONS.values() for node in replacement]
    assert all(
        replacements and len(replacements) == len(set(replacements))
        for replacements in MIGRATIONS.values()
    ), 'Each migrated witness retains a nonempty set of distinct replacement identities'
    assert not set(successors) & set(MIGRATIONS) and set(successors) <= set(nodes()), (
        'Migration targets are current witnesses, never retired aliases or absent tests'
    )
    unchanged = [node for node in SHIPPED['nodes'] if node not in MIGRATIONS]
    assert unchanged and migrated_inventory(unchanged) == unchanged, (
        'Every unmapped frozen identity remains required verbatim'
    )
    required = migrated_inventory(SDK_SCRATCH_MIGRATIONS)
    groups = json.loads(POLICY.read_text())['groups']
    inventory = nodes()
    for group in ('quick', 'full'):
        selected = set(expand(groups[group], inventory)) | set(expand(groups['app'], inventory))
        assert set(required) <= selected, (
            'Both ordinary routes retain every SDK scratch lifecycle case'
        )


def test_public_bootstrap_migrations_retain_frozen_inputs_and_live_successors():
    previous = {
        node
        for node in SHIPPED['nodes']
        if 'test_e04_t12_cut_configuration.py::' in node
        or node.endswith((
            '::test_cutover_resnapshots_newer_main_without_mutating_source',
            '::test_cutover_checklist_covers_settings_and_owner_boundary',
            '::test_e04_t12_transformed_snapshot_keeps_the_content_workflow_observer',
        ))
    }
    assert previous and previous <= set(MIGRATIONS), (
        'Public bootstrap: every independently frozen bootstrap witness has an explicit migration'
    )
    for old in PUBLIC_BOOTSTRAP_INPUTS:
        assert set(MIGRATIONS[old]) == set(PUBLIC_BOOTSTRAP_REPLACEMENTS), (
            'Public bootstrap: all aliases in the retired kit share the complete absence contract'
        )
    current = set(nodes())
    successors = {target for old in previous for target in MIGRATIONS[old]}
    assert successors <= current and not successors & set(MIGRATIONS), (
        'Public bootstrap: bootstrap successors are collected live witnesses, never aliases'
    )
    for tool in ('cutover.py', 'snapshot.py', 'spdx.py'):
        assert any(target.endswith('[' + tool + ']') for target in successors), (
            'Public bootstrap: bootstrap migrations retain each retired-executable absence witness'
        )
    assert any(
        target.endswith('::test_current_public_workflows_keep_the_content_observer')
        for target in successors
    ), 'Public bootstrap: current workflow mutation coverage survives retiring the snapshotter'
    for name in (
        'test_production_sources_carry_bsd_spdx',
        'test_scrub_is_repeatable_and_preserves_sdk_use',
    ):
        assert any(node.endswith('::' + name) for node in current), (
            'Public bootstrap: retiring bootstrap tools retains live SPDX and scrub witnesses'
        )


def test_no_successor_named_after_release_26_20_can_be_dropped():
    # Before: one full inventory walk for each renamed test. After: one walk over the successors.
    groups = json.loads(POLICY.read_text())['groups']
    required = sorted({
        node for replacements in (AFTER_26_20 | BEFORE_26_20).values() for node in replacements
    })

    def errors(inventory, group):
        selected = expand(groups[group], inventory) + expand(groups['app'], inventory)
        return selection_errors({'nodes': selected}, inventory, required)

    for group in ('quick', 'full'):
        assert not errors(required, group), 'Every successor runs in both ordinary groups'
        for missing in required:
            assert 'omitted' in errors([node for node in required if node != missing], group), (
                f'Dropping a successor is noticed: {missing}'
            )


@pytest.mark.parametrize('tool', ['cutover.py', 'snapshot.py', 'spdx.py'])
def test_bootstrap_migrations_refuse_each_missing_tool_witness(tool):
    # All retired aliases share this contract, proven above. Exercise each distinct
    # missing-successor class once instead of repeating identical inventory walks.
    groups = json.loads(POLICY.read_text())['groups']
    required = PUBLIC_BOOTSTRAP_REPLACEMENTS
    assert set(required) <= set(collected()), 'Every replacement is a collected test'
    inventory = list(dict.fromkeys(required))
    missing = next(node for node in required if node.endswith('[' + tool + ']'))
    for group in ('quick', 'full'):
        selected = expand(groups[group], inventory) + expand(groups['app'], inventory)
        assert not selection_errors({'nodes': selected}, inventory, required), (
            'Public bootstrap: ordinary execution retains all retired-tool absence witnesses'
        )
        damaged = [node for node in inventory if node != missing]
        selected = expand(groups[group], damaged) + expand(groups['app'], damaged)
        assert 'omitted' in selection_errors({'nodes': selected}, damaged, required), (
            'Public bootstrap: deleting any distinct tool witness makes inventory retention refuse'
        )


@pytest.mark.parametrize(
    'retired',
    [
        old
        for old in MIGRATIONS
        if old not in PUBLIC_BOOTSTRAP_INPUTS
        and old not in SDK_SCRATCH_MIGRATIONS
        and old not in AFTER_26_20
        and old not in BEFORE_26_20
    ],
    ids=[
        'desktop-linux',
        'desktop-macos',
        'scan-sequential',
        'scan-independent',
        'diagnostics',
        *[
            f'nightly-{platform}-{event}'
            for platform in ('linux', 'macos')
            for event in ('pull_request', 'push', 'schedule')
        ],
        'axis-nonfirst',
        'axis-absent-zero',
        'axis-zero-absent',
        'foreign-scan-path',
        *[f'catalogue-{index}' for index in range(21)],
        'status-results-banner',
        'native-forwarding-controls',
        *[f'collection-{index}' for index in range(len(SCAN_DELIVERY_NODES))],
        'linked-absolute',
        'linked-parent',
        'linked-fit',
        'linked-save',
        'current-public-workflows',
        'save-as-new-name',
        'table-header-count',
        'library-warning-fixed-copy',
        'nonpositive-retention',
        'scan-time-old-record',
        'scan-time-old-pair',
        'scan-time-second-interval',
        *[f'pin-reader-{name}' for name in ('canonical', 'wrong-table', 'extra-table', 'invalid')],
    ],
)
def test_inventory_migration_refuses_every_dropped_successor(retired):
    # Before: walks over the whole inventory. After: over the successors alone, because a group
    # takes each name by its own path.
    groups = json.loads(POLICY.read_text())['groups']
    required = migrated_inventory([retired])
    assert set(required) <= set(collected()), 'Every successor is a collected test'
    inventory = list(dict.fromkeys(required))
    for group in ('quick', 'full'):
        selected = expand(groups[group], inventory) + expand(groups['app'], inventory)
        assert not selection_errors({'nodes': selected}, inventory, required), (
            'Ordinary execution includes every replacement of each frozen witness'
        )
        for successor in required:
            damaged = [node for node in inventory if node != successor]
            selected = expand(groups[group], damaged) + expand(groups['app'], damaged)
            assert 'omitted' in selection_errors({'nodes': selected}, damaged, required), (
                'A named migration cannot conceal the loss of any replacement witness; '
                f'group={group}, previous={retired}, missing={successor}'
            )


@pytest.mark.parametrize('group', ['quick', 'full'])
def test_shipped_groups_retain_the_frozen_inventory(group):
    groups = json.loads(POLICY.read_text())['groups']
    selected = expand(groups[group], nodes())
    if BASE['repo'] == 'edi':
        selected += expand(groups['app'], nodes())
    old = json.loads(SHIPPED['files']['tests/test-groups.json'])['groups']
    required = expand(old[group], SHIPPED['nodes'])
    if BASE['repo'] == 'edi':
        required += expand(old['app'], SHIPPED['nodes'])
    missing = set(migrated_inventory(SHIPPED['nodes'])) - set(nodes())
    missing_by_source = Counter(node.split('::')[0] for node in missing)
    assert not missing, (
        'Every accepted identity remains available, including policy helper tests. '
        f'Missing identities by source: {sorted(missing_by_source.items())}'
    )
    errors = selection_errors({'nodes': selected}, nodes(), migrated_inventory(required))
    assert not errors, (
        'shipped cadence keeps the frozen identities available to ordinary full execution'
    )


def test_shipped_nightly_cohort_is_explicit_nonempty_and_retained():
    groups = json.loads(POLICY.read_text())['groups']
    group = 'nightly' if BASE['repo'] == 'crysta' else 'nightly-only'
    old = json.loads(SHIPPED['files']['tests/test-groups.json'])['groups'][group]['paths']
    paths = groups[group]['paths']
    assert paths, 'the shipped nightly cohort stays nonempty'
    approved = json.loads((ROOT / 'tests/fixtures/joint_series/cadence.json').read_text())
    slow = set(approved['slow_paths'])
    added = {
        'tests/system/py/test_project_transactions.py',
        'tests/system/py/test_tutorial_assistant_create.py',
        'tests/system/py/test_tutorial_command_line_workflows.py',
        'tests/system/py/test_tutorial_recipe_native_states.py',
    }
    assert set(paths) == set(old) | slow | added | set(approved['nightly_additions']), (
        'The shipped nightly cohorts and the named nightly supplements remain explicit'
    )
    assert len(paths) == len(set(paths)), 'Nightly paths are unique'
    collected = {n.split('::')[0] for n in nodes()}
    assert set(paths) - slow <= collected, (
        'Ordinary nightly Python tests retain their per-test inventory'
    )
    workflow = document(ROOT / '.github/workflows/ci.yml')
    slow_step = next(
        step
        for step in workflow['jobs']['system']['steps']
        if step.get('name') == 'Seeded series (slow cadence)'
    )
    manifest = tomllib.loads((ROOT / 'pixi.toml').read_text())
    slow_task = manifest['tasks']['slow-seeded-series']
    assert slow_task['cmd'] == ['bash', 'tools/ci/slow-seeded-series.sh', group], (
        'The scheduled task selects the declared nightly-only test group'
    )
    assert set(groups[group]['slow_paths']) == slow and all(
        (ROOT / path).is_file() for path in slow
    ), 'The dedicated slow-series task retains every named Python file'
    assert 'pixi run slow-seeded-series' in slow_step['run'], (
        'The Linux system route continues to execute the slow-series task'
    )
    weekly = groups['weekly-only']['paths']
    assert weekly == [
        'tests/integration/py/test_cif_import_contract.py',
        'tests/system/py/test_cif_public_entrances.py',
    ], 'ADR-0145 retains both CIF matrices in the dedicated cohort'
    assert set(weekly) <= collected and not set(weekly) & set(paths), (
        'Both CIF files remain collected and separate from the nightly-only list'
    )
    for event, inputs, expected in (
        ('pull_request', {}, False),
        ('push', {}, False),
        ('workflow_dispatch', {'inputs.scheduled': True}, False),
        ('workflow_dispatch', {'inputs.macos_full': True}, False),
        ('workflow_dispatch', {'inputs.release': True}, True),
    ):
        route = ci_route(
            workflow['jobs'],
            event,
            'dev' if event == 'pull_request' else '',
            ref='refs/heads/dev',
            bindings=inputs,
        )
        assert active(workflow['jobs']['cif'], event, **route) == expected, (
            'ADR-0145 schedules the Linux CIF parts on candidates only'
        )


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
@pytest.mark.parametrize('platform', ['linux-64', 'osx-arm64'])
def test_shipped_suite_paths_execute_their_cohort_and_propagate_failures(
    tmp_path, event, platform
):
    workflow = document(ROOT / '.github/workflows/ci.yml')
    if 'macos_only' in workflow['jobs']['changes']['outputs']:
        check_full_system_route(tmp_path, workflow, event, platform)
        return
    for release in (False, True) if event == 'workflow_dispatch' else (False,):
        baseline = yaml.safe_load(SHIPPED['files']['.github/workflows/ci.yml'])
        if BASE['repo'] == 'edi':
            nightly = event == 'schedule' or release
            if not nightly:
                baseline['jobs']['system']['if'] = False
            for key, _, step, _ in suite_steps(baseline, event, platform, 'edi', release=release):
                if key[2] == 'Tests (declared group, C++ unit, unit and integration)':
                    step.setdefault('env', {})['EDI_RUN_NIGHTLY_ONLY'] = str(nightly).lower()
                if key[2] == 'Tests (declared group, system part)':
                    step['env']['EDI_RUN_NIGHTLY_ONLY'] = 'true'
                if key[2] == "The app group's Python tests (tests/integration/app)" and (
                    event == 'workflow_dispatch' and not release
                ):
                    step['if'] = False
            system_steps = [
                (job, step, ctx)
                for key, job, step, ctx in suite_steps(
                    workflow, event, platform, 'edi', release=release
                )
                if key[2] == 'Tests (declared group, system part)'
            ]
            expected = 3 * (len(workflow[True]['schedule']) if event == 'schedule' else 1)
            assert len(system_steps) == (expected if nightly else 0), (
                'Each platform runs all three system shards only at night and for release'
            )
            for job, step, ctx in system_steps:
                for core_only in (False, True):
                    env = run_settings(workflow, job, step, ctx | {'inputs.core_only': core_only})[
                        1
                    ]
                    assert env.get('EDI_RUN_NIGHTLY_ONLY') == 'true', (
                        'Every selected system shard retains its nightly cohort'
                    )
        assert not cadence_errors(
            tmp_path,
            baseline,
            workflow,
            event,
            platform,
            BASE['repo'],
            release=release,
        ), 'Shipped suite paths retain actual task calls, nightly selection and failure outcomes'


def check_full_system_route(tmp_path, workflow, event, platform):
    jobs = workflow['jobs']
    macos = platform == 'osx-arm64'
    if event == 'schedule':
        scheduler = document(ROOT / '.github/workflows/dev-nightly.yml')
        command = scheduler['jobs']['dispatch']['steps'][0]['run']
        assert 'ci.yml --repo "$REPO" --ref dev -f scheduled=true' in command, (
            'The nightly clock dispatches the full Linux suite on dev'
        )
        assert 'ci.yml --repo "$REPO" --ref dev -f macos_full=true' in command, (
            'The weekly clock dispatches the full macOS suite on dev'
        )
        event = 'workflow_dispatch'
        options = {'inputs.scheduled': not macos, 'inputs.macos_full': macos}
    else:
        options = {'inputs.release': event == 'workflow_dispatch'}
    route = ci_route(
        jobs,
        event,
        'dev' if event == 'pull_request' else '',
        ref='refs/heads/dev',
        bindings=options,
    )
    if macos:
        weekly = bool(options.get('inputs.macos_full'))
        assert route['bindings']['needs.changes.outputs.macos_cadence'] == (
            'push' if weekly else 'platform' if event == 'workflow_dispatch' else 'pr'
        ), 'The weekly macOS dispatch selects the broad test plan and other routes stay scoped'
        assert active(jobs['system-macos'], event, **route) == weekly, (
            'The portable system suite runs on macOS in the weekly full run only'
        )
        if event == 'workflow_dispatch':
            assert reaches_current_gate(jobs, event, 'test-macos', MACOS_APP_TESTS, route), (
                'The weekly full run and candidate both execute their selected macOS app cases'
            )
        return
    job = jobs['system']
    expected = event == 'workflow_dispatch'
    assert active(job, event, **route) == expected, (
        'The Linux system cohort runs in the full dispatched routes'
    )
    if expected:
        parts = job['strategy']['matrix']['part']
        count, tier = 44, 'system'
        assert parts == list(range(1, count + 1)), (
            'The complete numbered system matrix runs each Linux part once'
        )
        assert (job['env']['SYSTEM_PARTS'], job['env']['SYSTEM_TIER']) == (count, tier), (
            'Each system shard receives the correct partition count and test tier'
        )
        check_system_invocation(tmp_path, workflow, job, route['bindings'], count, tier)


def check_system_invocation(tmp_path, workflow, job, bindings, count, tier):
    step = next(s for s in job['steps'] if 'system-tests-part ' in s.get('run', ''))
    ctx = {
        **bindings,
        'matrix.part': count,
        'runner.os': 'macOS' if tier == 'all' else 'Linux',
        'github.workspace': str(tmp_path),
        'github.run_id': '42',
        'needs.changes.outputs.crysta_sha': 'a' * 40,
        'github.run_attempt': '1',
        'needs.build-linux.outputs.app_attempt': '1',
        'needs.build-macos.outputs.app_attempt': '1',
    }
    run = dict(workflow, env={})
    format_job = dict(job, defaults={'run': {'shell': 'bash'}})
    status, calls = invoke_step(tmp_path, run, format_job, step, ctx, failure='system-tests-part')
    assert status == 23 and calls[0]['argv'] == [
        'run',
        'system-tests-part',
        str(count),
        str(count),
        tier,
    ], 'The system step preserves a failed test command and passes its last part unchanged'
    assert calls[0]['nightly']['EDI_RUN_NIGHTLY_ONLY'] == 'true', (
        'Full system jobs include the separately scheduled observer files'
    )


@pytest.fixture(scope='module')
def accepted_cadence_errors(tmp_path_factory):
    baseline = yaml.safe_load(SHIPPED['files']['.github/workflows/ci.yml'])
    return cadence_errors(
        tmp_path_factory.mktemp('accepted'),
        baseline,
        baseline,
        'schedule',
        'linux-64',
        BASE['repo'],
    )


@pytest.mark.parametrize(
    'damage',
    [
        'drop-step',
        'skip-step',
        'advisory-step',
        'skip-job',
        'advisory-job',
        'unmet-prerequisite',
        'mask-exit',
        'wrong-platform',
        'omit-cohort',
    ],
)
def test_shipped_cadence_gate_reaches_each_execution_escape(
    tmp_path, accepted_cadence_errors, damage
):
    baseline = yaml.safe_load(SHIPPED['files']['.github/workflows/ci.yml'])
    assert not accepted_cadence_errors, (
        'cadence mutation controls begin at independently accepted executable main policy'
    )
    bad = copy.deepcopy(baseline)
    _, job, step, _ = next(suite_steps(bad, 'schedule', 'linux-64', BASE['repo']))
    if damage == 'drop-step':
        job['steps'].remove(step)
    elif damage == 'skip-step':
        step['if'] = '${{ false }}'
    elif damage == 'advisory-step':
        step['continue-on-error'] = True
    elif damage == 'skip-job':
        job['if'] = '${{ false }}'
    elif damage == 'advisory-job':
        job['continue-on-error'] = True
    elif damage == 'unmet-prerequisite':
        job['needs'] = ['absent-required-predecessor']
    elif damage == 'mask-exit':
        step['run'] = '{\n' + step['run'] + '\n} || true'
    elif damage == 'wrong-platform':
        job['runs-on'] = 'macos-15'
    else:
        step['run'] = 'true'
    assert cadence_errors(tmp_path, baseline, bad, 'schedule', 'linux-64', BASE['repo']), (
        'missing, skipped, advisory, swallowed, misplaced or empty execution refuses'
    )


def test_shipped_nightly_has_clock_and_manual_triggers_separate_from_pr_requests():
    workflow = document(ROOT / '.github/workflows/ci.yml')
    trigger = workflow.get('on', workflow.get(True, {}))
    scheduler = document(ROOT / '.github/workflows/dev-nightly.yml')
    clock = scheduler.get('on', scheduler.get(True, {}))
    assert clock['schedule'] == [{'cron': '0 5 * * *'}], (
        'The daily dev dispatcher keeps the published UTC clock'
    )
    assert 'workflow_dispatch' in trigger, 'Tests retains the manual recovery entry'
    assert 'schedule' not in trigger, 'Tests receives its nightly dispatch from one clock'
    assert set(trigger['pull_request']['types']) == {
        'opened',
        'synchronize',
        'reopened',
        'ready_for_review',
    }, 'The fast PR run starts for the current PR head lifecycle'
    concurrency = workflow['concurrency']['group']
    formatted = re.fullmatch(
        r"\$\{\{\s*format\('([^']+)',\s*(.+?),\s*(.+?)\)\s*\}\}", concurrency, re.DOTALL
    )
    assert formatted, 'The Tests workflow composes the event and source into a concurrency group'
    events = [
        ('pull_request', {'github.event.pull_request.number': 75}),
        ('push', {}),
        ('workflow_dispatch', {}),
        ('workflow_dispatch', {'inputs.scheduled': True}),
        ('workflow_dispatch', {'inputs.macos_full': True}),
    ]
    pattern, *parts = formatted.groups()
    groups = [
        pattern.format(
            *(
                expression_value(
                    part,
                    event,
                    ref='refs/heads/dev',
                    bindings={'github.event.pull_request.number': '', **inputs},
                )
                for part in parts
            )
        )
        for event, inputs in events
    ]
    assert len(set(groups)) == len(events), (
        'PR, push, manual, nightly and weekly runs retain distinct concurrency groups'
    )


ACCEPTED_LINUX = json.loads(
    (ROOT / 'tests/fixtures/ci_cadence/edi-cutover-linux.json').read_text(encoding='utf-8')
)['jobs']
FULL_ROUTES = {
    'schedule': [{'scheduled': True}],
    'workflow_dispatch': [{}, {'release': True}],
}


def fast_steps():
    """Pick the accepted steps that ADR-0147 keeps on the fast route."""
    return {
        job: {
            title: dict(step)
            for title, step in steps.items()
            if job in FAST_JOBS or title in FAST_BUILD_STEPS
        }
        for job, steps in ACCEPTED_LINUX.items()
        if job in FAST_JOBS | {'build-linux'}
    }


def linux_errors(workflow, event, accepted, route=None):
    titles = {title for steps in accepted.values() for title in steps}
    event = 'workflow_dispatch' if event == 'schedule' else event
    now = linux_steps(workflow, event, titles=titles, **(route or {}))
    return step_errors(accepted, steps_by_job(now), CHANGES)


def assert_linux_step_limits(workflow):
    for job in sorted(ACCEPTED_LINUX.keys() | LINUX_STEP_LIMITS.keys() | {'two-threads-linux'}):
        steps = workflow['jobs'].get(job, {}).get('steps', [])
        observed = Counter(
            (
                s.get('name') or s.get('id') or s.get('uses') or f'step {index}',
                s['timeout-minutes'],
            )
            for index, s in enumerate(steps, 1)
            if 'timeout-minutes' in s
        )
        expected = Counter(LINUX_STEP_LIMITS.get(job, {}).items())
        assert observed == expected, (
            f'{job} step timeout-minutes changed. '
            f'Expected {list((expected - observed).elements())}, '
            f'observed {list((observed - expected).elements())}'
        )


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
def test_linux_keeps_frozen_groups_and_gate_commands(event):
    # Before: hashes of a workflow from October 2026. After: the readable steps of release 26.20,
    # with each later change named in linux_changes.py.
    workflow = document(ROOT / '.github/workflows/ci.yml')
    if event not in FULL_ROUTES:
        accepted = fast_steps()
        build = accepted['build-linux'][APP_BUILD]
        build['env'] = {**build['env'], 'FAST': 'true'}
        assert {title for steps in accepted.values() for title in steps} >= FAST_BUILD_STEPS, (
            'Every named build step of the fast route is an accepted step'
        )
        assert not linux_errors(workflow, event, accepted), (
            'ADR-0147: a pull request and a push to dev keep the build and lint steps'
        )
        return
    assert not (budget_errors := system_job_budget_errors(workflow)), (
        f'ADR-0147: system routes use their exact runner and test budgets: {budget_errors}'
    )
    for route in FULL_ROUTES[event]:
        errors = linux_errors(workflow, event, ACCEPTED_LINUX, route)
        assert not errors, (
            f'A full route keeps every accepted Linux step with its reviewed changes: {errors}'
        )
    assert_linux_step_limits(workflow)
    if event == 'schedule':
        for name, old, minutes in (('system', 90, 115), ('system-macos', 30, 120)):
            for field in ('JOB_MINUTES', 'timeout-minutes'):
                damaged = copy.deepcopy(workflow)
                job = damaged['jobs'][name]
                settings = job['env'] if field == 'JOB_MINUTES' else job
                for replacement in (old, minutes - 1):
                    settings[field] = replacement
                    assert system_job_budget_errors(damaged) == [
                        f'{name}: {field} must be {minutes}, got {replacement}'
                    ], 'A stale or unequal budget fails even when the other budget is correct'
                del settings[field]
                assert system_job_budget_errors(damaged) == [
                    f'{name}: {field} must be {minutes}, got None'
                ], 'A missing job field fails even when the other budget is correct'
            damaged = copy.deepcopy(workflow)
            job = damaged['jobs'][name]
            job['steps'] = [
                *job['steps'],
                {'name': 'Override control', 'env': {'JOB_MINUTES': old}},
            ]
            assert system_job_budget_errors(damaged) == [
                f'{name}: Override control: JOB_MINUTES must stay {minutes}'
            ], 'A step cannot restore a stale test budget despite correct job fields'
    archive = workflow['jobs']['crysta-sdk']
    assert archive['uses'] == './.github/workflows/crysta-archives.yml', (
        'The full edi cadence consumes the published engine build and observer qualification'
    )
    for file, job, title, command in OWN_STEPS:
        steps = document(ROOT / '.github/workflows' / file)['jobs'][job]['steps']
        found = [step for step in steps if step.get('name') == title]
        assert [step['run'] for step in found] == [command], (
            f'The work that left an accepted step runs in one of its own: {title}'
        )
        assert not found[0].get('continue-on-error'), (
            f'A step split from an accepted Linux gate must still fail the job: {title}'
        )


@pytest.mark.parametrize(
    'damage', ['command', 'condition', 'setting', 'missing', 'undone-change', 'no-part']
)
def test_the_linux_step_comparison_notices_each_unnamed_change(damage):
    parts = copy.deepcopy(
        linux_steps(
            document(ROOT / '.github/workflows/ci.yml'),
            'workflow_dispatch',
            scheduled=True,
            titles={title for found in ACCEPTED_LINUX.values() for title in found},
        )
    )
    steps = copy.deepcopy(steps_by_job(parts))
    assert not step_errors(ACCEPTED_LINUX, steps, CHANGES), 'The comparison starts without errors'
    title = 'cppcheck (zero findings)'
    step = steps['static-linux'][title]
    if damage == 'command':
        step['command'] = 'true'
    elif damage == 'condition':
        step['if'] = "hashFiles('absent') != ''"
    elif damage == 'setting':
        step['env']['PYTEST_ADDOPTS'] = '-k nothing'
    elif damage == 'missing':
        del steps['static-linux'][title]
    elif damage == 'no-part':
        title = 'Check the browser fit routes and science'
        chosen = [found[title] for (job, _), found in parts.items() if job == 'test-webassembly']
        for part in chosen:
            part['command'] = part['command'].replace('case "true"', 'case "false"')
        steps = steps_by_job(parts)
    else:
        title = 'Seeded series (slow cadence)'
        steps['system'][title]['command'] = ACCEPTED_LINUX['system'][title]['command']
    errors = step_errors(ACCEPTED_LINUX, steps, CHANGES)
    assert errors, f'The comparison notices the damage: {damage}'
    assert all(title in error for error in errors), 'It names the damaged step and no other'


SLOW_ASSISTANT_UI = {
    'fitSequenceGoesOnPastFcjFromZero': '510000',
    'aTermHeldAtTheEndGivesTheSameRowsAsTheCommandLine': '420000',
    'assistantSequenceAdoptsAnAutoBackground': '390000',
}
ASSISTANT_UI_SCRIPT = 'tools/ci/app-test-assistant-ui.sh'


def assistant_ui_calls(tmp_path, source, functions, *, mode=None, failure=''):
    tmp_path.mkdir(exist_ok=True)
    wrapper = tmp_path / 'wrapper.sh'
    wrapper.write_text(source)
    runner = tmp_path / 'assistant-ui'
    runner.write_text(
        '#!/bin/bash\n'
        'if [[ $1 == -functions ]]; then\n'
        + ''.join(f"  printf '%s\\n' '{name}()'\n" for name in functions)
        + '  exit 0\nfi\n'
        'if [[ "$*" == *-datatags* ]]; then exit 0; fi\n'
        '{ printf \'%s\\t%s\' "$QT_QPA_PLATFORM" "$QTEST_FUNCTION_TIMEOUT";'
        ' printf \'\\t%s\' "$@"; printf \'\\n\'; } >> "$CALLS"\n'
        'if [[ -n $FAILURE && " $* " == *" $FAILURE "* ]]; then exit 23; fi\n',
        newline='\n',
    )
    runner.chmod(0o755)
    calls = tmp_path / 'calls'
    calls.unlink(missing_ok=True)
    env = {**os.environ, 'CALLS': str(calls), 'FAILURE': failure}
    for key in (
        'EDI_ASSISTANT_UI_CASES',
        'EDI_ASSISTANT_UI_PART',
        'EDI_OUTCOMES',
        'QT_QPA_PLATFORM',
        'QTEST_FUNCTION_TIMEOUT',
    ):
        env.pop(key, None)
    if mode or failure:
        # Without EDI_OUTCOMES, outcomes.py lists nothing and returns the program's own result. The
        # default run uses it; the many others take this short form of the same.
        shim = tmp_path / 'short/python3'
        shim.parent.mkdir(exist_ok=True)
        shim.write_text(
            '#!/bin/bash\n[[ $1 == tools/ci/outcomes.py ]] || exit 2\n'
            '[[ $2 == qt-run ]] || exit 0\nshift 2\nexec "$@"\n',
            newline='\n',
        )
        shim.chmod(0o755)
        env['PATH'] = f'{shim.parent}{os.pathsep}{env["PATH"]}'
    if mode is not None:
        env['EDI_ASSISTANT_UI_CASES'] = mode
    run = subprocess.run(
        [environment_bash(), wrapper.as_posix(), runner.as_posix()],
        cwd=ROOT,
        env=env,
        capture_output=True,
        text=True,
        timeout=20,
        check=False,
    )
    observed = calls.read_text().splitlines() if calls.exists() else []
    return run.returncode, [tuple(line.split('\t')) for line in observed]


def nightly_assistant_ui_modes(wrapper):
    permitted = re.search(r'^case "\$mode" in\n\s+([a-z0-9_|-]+)\) ;;', wrapper, re.MULTILINE)
    assert permitted, 'The assistant UI wrapper must declare its permissible modes'
    modes = set(permitted[1].split('|'))
    assert {'all', 'ordinary', 'shown', 'sequence', 'shown-sequence', 'load'} <= modes, (
        'The assistant UI wrapper must retain its modes'
    )
    workflow = document(ROOT / '.github/workflows/ci.yml')
    titles = {
        step['name']
        for step in workflow['jobs']['test-linux']['steps']
        if 'EDI_ASSISTANT_UI_CASES' in step.get('env', {})
    }
    named = ' '.join(
        str(step['env']['EDI_ASSISTANT_UI_CASES'])
        for step in workflow['jobs']['test-linux']['steps']
        if step.get('name') in titles
    )
    unused = modes - set(re.findall(r'[a-z][a-z0-9_-]*', named))
    assert not unused, f'Every mode of the wrapper is run by a job of the workflow: {unused}'
    scheduled = Counter(
        (
            step['env']['EDI_ASSISTANT_UI_CASES'],
            step['env'].get('EDI_ASSISTANT_UI_PART'),
            step['command'],
        )
        for shard in linux_steps(workflow, 'schedule', titles=titles).values()
        for step in shard.values()
    )
    script = f'pixi run -e app --skip-deps bash {ASSISTANT_UI_SCRIPT} build/app/app/'
    first_part_adds_the_task = (
        'case "$EDI_ASSISTANT_UI_PART" in\n'
        '1/*) pixi run -e app --skip-deps app-test-assistant-ui ;;\n'
        f'*) {script}edi_assistant_ui_tests ;;\n'
        'esac'
    )
    # 58a33ec37: the night cuts each group into the parts that ADR-0147 counts.
    commands = {
        'ordinary': (9, first_part_adds_the_task),
        'shown': (4, script + 'edi_assistant_ui_tests'),
        'sequence': (5, script + 'edi_assistant_ui_tests'),
        'load': (2, script + 'edi_load_attempt_tests'),
    }
    assert scheduled == Counter(
        (mode, f'{part}/{count}', command)
        for mode, (count, command) in commands.items()
        for part in range(1, count + 1)
    ), 'The Linux schedule must run each part of each complementary assistant UI group once'
    return [mode for mode in commands if mode != 'load']


def assert_assistant_ui_companions(source):
    main = source.split('int main(', 1)[1]
    dispatch = re.findall(
        r'^        if \(argc > 1 && QByteArray\(argv\[1\]\) == "--companion-suites"\) \{\n'
        r'(.*?)^        \}',
        main,
        re.MULTILINE | re.DOTALL,
    )
    expected = (
        'std::vector<char*> rest(argv, argv + argc + 1); rest.erase(rest.begin() + 1); '
        'return run_suites(argc - 1, rest.data(), '
        '{connection_services_tests, copilot_follow_up_tests});'
    )
    assert [' '.join(body.split()) for body in dispatch] == [expected], (
        'Both companion suites must run unfiltered and contribute their failure counts'
    )
    runner = (ROOT / 'app/tests/combined_suites.hpp').read_text()
    assert ' failed += suites.begin()[suite](argc, argv); } } return failed; }' in ' '.join(
        runner.split()
    ), 'A combined program must run each suite and add its failures to the result'
    for function, suite in (
        ('connection_services_tests', 'ConnectionServicesTests'),
        ('copilot_follow_up_tests', 'CopilotFollowUpTests'),
    ):
        implementation = (ROOT / f'app/tests/{function}.cpp').read_text()
        entry = re.search(
            rf'^int {function}\(int argc, char\*\* argv\) \{{\n(.*?)^\}}',
            implementation,
            re.MULTILINE | re.DOTALL,
        )
        assert entry and ' '.join(entry[1].split()) == (
            f'{suite} tests; return QTest::qExec(&tests, argc, argv);'
        ), f'The companion entry point must run its Qt suite and return its result: {function}'


def assistant_ui_functions(source):
    for name in SLOW_ASSISTANT_UI:
        data = re.search(
            rf'^    void {name}_data\(\) \{{\n(.*?)^    \}}', source, re.MULTILINE | re.DOTALL
        )
        assert data and [line.strip() for line in data[1].splitlines()] == [
            'QTest::addColumn<bool>("shown");',
            'QTest::newRow("Show actions off") << false;',
            'QTest::newRow("Show actions on") << true;',
        ], f'Each selected slow function must have just the two shown-action rows: {name}'
    slots = source.split('class AssistantUiTests', 1)[1].split('private slots:', 1)[1]
    return [
        name
        for name in re.findall(
            r'^    void (\w+)\(\)\s*\{', slots.rsplit('\n};', 1)[0], re.MULTILINE
        )
        if not name.endswith('_data')
        and name not in {'init', 'cleanup', 'initTestCase', 'cleanupTestCase'}
    ]


def assistant_ui_selections(calls):
    return Counter(
        (platform, timeout, selection)
        for platform, timeout, *arguments in calls
        for selection in arguments
    )


def check_nightly_assistant_ui(tmp_path):
    wrapper = (ROOT / ASSISTANT_UI_SCRIPT).read_text()
    source = (ROOT / 'app/tests/assistant_ui_tests.cpp').read_text()
    assert_assistant_ui_companions(source)
    without_copilot = source.replace('tests, copilot_follow_up_tests});', 'tests});', 1)
    with pytest.raises(AssertionError, match='Both companion suites must run'):
        assert_assistant_ui_companions(without_copilot)
    functions = assistant_ui_functions(source)
    expected = Counter(
        ('offscreen', '', name) for name in functions if name not in SLOW_ASSISTANT_UI
    )
    expected['offscreen', '', '--companion-suites'] = 1
    for name, timeout in SLOW_ASSISTANT_UI.items():
        expected['offscreen', '', f'{name}:Show actions off'] = 1
        expected['offscreen', timeout, f'{name}:Show actions on'] = 1

    grouped = Counter()
    failures = []
    for mode in [*nightly_assistant_ui_modes(wrapper), None]:
        code, calls = assistant_ui_calls(tmp_path, wrapper, functions, mode=mode)
        assert code == 0 and calls, f'Assistant UI mode {mode} must run its selected tests'
        if mode is None:
            assert assistant_ui_selections(calls) == expected, (
                'The default mode must run every function and companion suite with its watchdog'
            )
        else:
            grouped.update(assistant_ui_selections(calls))
        failures += [(mode, first, calls) for _, _, first, *_ in calls]

    def still_runs(number, failure):
        mode, first, calls = failure
        folder = tmp_path / f'failure-{number}'
        code, attempted = assistant_ui_calls(folder, wrapper, functions, mode=mode, failure=first)
        assert code != 0 and attempted == calls, (
            f'A Qt failure must keep mode {mode} red and let later rows run: {first}'
        )

    with ThreadPoolExecutor(4) as pool:
        list(pool.map(still_runs, range(len(failures)), failures))
    macos = Counter()
    for mode in ('ordinary', 'shown-sequence'):
        macos.update(
            assistant_ui_selections(assistant_ui_calls(tmp_path, wrapper, functions, mode=mode)[1])
        )
    assert macos == expected, 'The two parts of macOS must run the default selection as well'
    assert grouped == expected, (
        'The scheduled groups must run exactly the default selection with no duplicate case'
    )

    omitted = 'testPreferencesSpinBoxSteps'
    keep = 'ordinary+=("$name") ;;'
    damaged = wrapper.replace(keep, f'[[ $name == {omitted} ]] || {keep}', 1)
    code, calls = assistant_ui_calls(tmp_path, damaged, functions)
    assert (
        damaged != wrapper
        and code == 0
        and expected - assistant_ui_selections(calls) == {('offscreen', '', omitted): 1}
    ), 'The default selection guard must detect exactly the planted missing function'


def check_assistant_ui_run_each(tmp_path):
    for native, providers in ((0, 0), (139, 0), (0, 23), (139, 23)):
        run = subprocess.run(
            [
                environment_bash(),
                str(ROOT / 'tools/ci/run-each.sh'),
                f'echo native-ui; exit {native}',
                f'echo provider-pytest; exit {providers}',
            ],
            cwd=tmp_path,
            capture_output=True,
            text=True,
            timeout=5,
            check=False,
        )
        assert run.stdout.splitlines() == ['native-ui', 'provider-pytest'], (
            'The native failure must leave the following provider pytest runnable'
        )
        assert (run.returncode != 0) == bool(native or providers), (
            'Either native or provider failure must keep the assistant UI task red'
        )


def native_scan_save_identity_faults(report, function, location, error, detail):
    other_line = re.sub(r'\d+(?=\)$)', lambda match: str(int(match[0]) + 1), location)
    other_assertion = "'the scale stayed unchanged' returned FALSE."
    return (
        (
            'different assertion at a different line in the registered function',
            report.replace(error, other_assertion, 1).replace(location, other_line, 1),
            1,
            1,
        ),
        ('different function', report.replace(function, 'unregisteredFailure', 1), 1, 1),
        (
            'different source file',
            report.replace('scan_save_tests.cpp', 'other_tests.cpp', 1),
            1,
            1,
        ),
        ('different source line', report.replace(location, other_line, 1), 1, 1),
        ('different assertion text', report.replace(error, other_assertion, 1), 1, 1),
        ('different observed value', report.replace(detail, '(0.75)', 1), 1, 1),
    )


def check_native_scan_save_outcomes(tmp_path):
    function = 'magneticScaleFollowsAHeldNuclearScale'
    node = f'app/tests/scan_save_tests.cpp::ScanSaveTests::{function}'
    # Before: this read the one entry the list held, and that failure is repaired. After: the list
    # holds none, so the real one excuses nothing, and a list of the test's own keeps the entry.
    registered = [
        row['nodeid']
        for row in tomllib.loads((ROOT / 'tools/ci/known-reds.toml').read_text())['test']
        if row['nodeid'].startswith('app/tests/scan_save_tests.cpp::')
    ]
    assert not registered, f'The native scan/save registry requires review: {registered}'
    location = 'app/tests/scan_save_tests.cpp(2843)'
    error = (
        "'std::abs(magnetic->value.get() - follows) < 1e-12 * std::abs(follows)' returned FALSE."
    )
    detail = '(0.0029297)'
    wrappers = tmp_path / 'scan-save-wrapper'
    wrappers.mkdir()
    for source in (ROOT / 'tools/ci').glob('*.py'):
        shutil.copy2(source, wrappers / source.name)
    (wrappers / 'known-reds.toml').write_text(
        '[[test]]\n'
        f'nodeid = "{node}"\n'
        'platforms = ["Linux"]\n'
        'owner = "edi"\n'
        'reason = "An entry of this test."\n'
        f'expires = {datetime.now(UTC).date() + timedelta(days=10)}\n'
        f'error = "{location} {error}"\n'
        f'message_contains = "{detail}"\n'
        'issue = "1"\n'
    )
    failure = (
        f'FAIL!  : ScanSaveTests::{function}() {error} {detail}\n   Loc: [/checkout/{location}]\n'
    )
    scan_end = (
        'Totals: 99 passed, 1 failed, 0 skipped, 0 blacklisted, 20ms\n'
        '********* Finished testing of ScanSaveTests *********\n'
    )
    companion = 'PASS   : SetAsideFolderTests::cleanupTestCase()\n'
    companion_end = (
        'Totals: 7 passed, 0 failed, 0 skipped, 0 blacklisted, 2ms\n'
        '********* Finished testing of SetAsideFolderTests *********\n'
    )
    active_exception = sys.platform == 'linux'
    complete = failure + scan_end + companion + companion_end
    extra_red = failure.replace(function, 'unregisteredFailure') + complete.replace(
        '99 passed, 1 failed', '98 passed, 2 failed'
    )
    cases = (
        ('registered red only', complete, 1, 0 if active_exception else 1),
        *native_scan_save_identity_faults(complete, function, location, error, detail),
        ('unregistered extra failure', extra_red, 2, 2),
        (
            'missing companion suite despite two totals',
            failure + scan_end + companion_end.splitlines(keepends=True)[0],
            1,
            1,
        ),
        (
            'ended before companion totals',
            failure + scan_end + companion + companion_end.splitlines(keepends=True)[-1],
            1,
            1,
        ),
    )

    def check(number, case, tools=wrappers):
        label, report, status, expected = case
        native = tmp_path / f'scan-save-{number}'
        # a71c87f80: the wrapper asks the program for its cases before it runs them.
        native.write_text(
            '#!/bin/sh\n'
            f'if [ "${{1:-}}" = -datatags ]; then echo "ScanSaveTests {function}"; exit 0; fi\n'
            f"cat <<'QT_OUTPUT'\n{report}QT_OUTPUT\nexit {status}\n"
        )
        native.chmod(0o755)
        run = subprocess.run(
            [sys.executable, str(tools / 'scan_save_outcomes.py'), str(native)],
            capture_output=True,
            text=True,
            timeout=10,
            check=False,
        )
        assert run.returncode == expected, (
            f'Native scan/save wrapper for {label} returned {run.returncode}, '
            f'expected {expected}. '
            f'{run.stdout}{run.stderr}'
        )

    with ThreadPoolExecutor(4) as pool:
        list(pool.map(check, range(len(cases)), cases))
    check(
        len(cases), ('a failure the shipped list does not hold', complete, 1, 1), ROOT / 'tools/ci'
    )


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
def test_linux_task_closure_cannot_reduce_the_frozen_execution(event, tmp_path):
    manifest = (ROOT / 'pixi.toml').read_text()

    def read_source(path):
        return (ROOT / path).read_text()

    assert not linux_closure_errors(SHIPPED, manifest, read_source, event), (
        'accepted Linux task dependencies and previously protected source '
        'closures remain executable on every declared event'
    )
    if event == 'schedule':
        check_native_scan_save_outcomes(tmp_path)
        check_nightly_assistant_ui(tmp_path)
        check_assistant_ui_run_each(tmp_path)
        unrelated = re.sub(
            r'^label-registry-check = .*$',
            'label-registry-check = "true"',
            manifest,
            flags=re.MULTILINE,
        )
        missing_ui = manifest.replace(
            ' tests/system/app/test_claude_account_journey.py --noconftest', ' --noconftest', 1
        )
        old_lifetime = manifest.replace(
            ' tests/fixtures/app_start/check_garbage_collection.py --noconftest',
            ' --noconftest',
            1,
        )
        for task, damaged in (
            ('label-registry-check', unrelated),
            ('app-test-assistant-ui', missing_ui),
            ('app-test-assistant-lifetime', old_lifetime),
        ):
            errors = linux_closure_errors(SHIPPED, damaged, read_source, event)
            assert (
                damaged != manifest
                and errors
                and all(error.endswith(':' + task) for error in errors)
            ), f'The cadence guard must reject a removed test or unrelated task change: {task}'


@pytest.mark.parametrize('event', ['pull_request', 'push'])
@pytest.mark.parametrize(
    'damage',
    [
        'no-op',
        'file-conditioned',
        'missing',
        'duplicate',
        'skipped',
        'advisory',
        'wrong-runner',
        'job-skipped',
        'job-advisory',
    ],
)
def test_linux_non_suite_guard_refuses_each_same_named_execution_escape(event, damage):
    baseline = yaml.safe_load(SHIPPED['files']['.github/workflows/ci.yml'])
    assert not linux_gate_errors(baseline, baseline, event, BASE['repo']), (
        'non-suite controls begin at independently accepted required execution'
    )
    damaged = copy.deepcopy(baseline)
    title = 'cppcheck' if BASE['repo'] == 'crysta' else 'Release policy checks offline'
    job = next(
        job
        for job in damaged['jobs'].values()
        if any(s.get('name') == title for s in job.get('steps', []))
    )
    step = next(s for s in job['steps'] if s.get('name') == title)
    if damage == 'no-op':
        step['run'] = 'true'
    elif damage == 'file-conditioned':
        step['if'] = "hashFiles('absent-ci-permission-marker') != ''"
    elif damage == 'missing':
        job['steps'].remove(step)
    elif damage == 'duplicate':
        job['steps'].append(copy.deepcopy(step))
    elif damage == 'skipped':
        step['if'] = '${{ false }}'
    elif damage == 'advisory':
        step['continue-on-error'] = True
    elif damage == 'wrong-runner':
        job['runs-on'] = 'macos-15'
    elif damage == 'job-skipped':
        job['if'] = '${{ false }}'
    else:
        job['continue-on-error'] = True
    assert linux_gate_errors(baseline, damaged, event, BASE['repo']), (
        'same-named non-suite gates cannot lose their command, required '
        'status, execution condition or Linux runner'
    )


@pytest.mark.parametrize('event', ['pull_request', 'push'])
@pytest.mark.parametrize('damage', ['task-no-op', 'task-dependency', 'source-no-op'])
def test_linux_source_guard_reaches_task_and_script_replacement(event, damage):
    manifest = (ROOT / 'pixi.toml').read_text()
    sources = dict(SHIPPED['execution_sources'])
    assert not linux_closure_errors(SHIPPED, manifest, sources.__getitem__, event), (
        'task/source controls begin at the accepted executable closure'
    )
    # The lint job calls the weakref check without a task now, so a selected task stands in.
    task = 'cpp-cppcheck' if BASE['repo'] == 'crysta' else 'label-registry-check'
    if damage == 'task-no-op':
        manifest, count = re.subn(
            r'^' + task + r' = .*$', task + ' = "true"', manifest, count=1, flags=re.MULTILINE
        )
        assert count == 1, 'the control replaces the actual selected task declaration'
    elif damage == 'task-dependency':
        pattern = r'^(per-pr-audit = .*depends-on = )\[[^\n]*?\]'
        manifest, count = re.subn(pattern, r'\g<1>[]', manifest, count=1, flags=re.MULTILINE)
        assert count == 1, 'the control drops a selected task dependency edge'
    else:
        sources['tools/ci/cpp-test.sh'] = '#!/bin/bash\ntrue\n'
        for path, fragments in {
            'tools/ci/crysta-source.sh': (
                # Before: the fetch from crysta's repository. After: the pin alone (ADR-0083).
                'crysta_sdk.py" pins',
                'echo "$SHA"',
                '>>"$GITHUB_OUTPUT"',
            ),
            'tools/ci/core-build.sh': (
                'bash tools/ci/build-crysta.sh',
                'bash tools/ci/crysta-src.sh',
                'cmake -S',
                'cmake --build "$EDI_BUILD_DIR" -j',
                '[ -z "${EDI_CORE_TARGETS:-}" ] || cmake',
                'cp "$CRYSTA_PREFIX/.crysta-sha"',
                "trap 'rm -f",
                'python tools/ci/edi_native.py restore;',
            ),
            'tools/ci/crysta-src.sh': (
                '. "$ROOT/tools/ci/producer-lock.sh";',
                'cat-file -e',
                'crysta_source_export.py',
                'crysta_source_receipt.py',
                'crysta_source_tree.py',
                'is_sdk_tree && return 0',
                'printf \'%s\\n\' "$SHA"',
            ),
        }.items():
            baseline = SHIPPED['execution_sources'][path]
            assert retains_work(
                path,
                baseline,
                baseline
                if path.endswith('crysta-source.sh')
                else '# changed comment\n' + baseline,
            ), (
                'Linux closure retains the frozen helper and admits comment-only edits '
                'to observed scripts'
            )
            assert not retains_work(path, baseline, '#!/bin/bash\nexit 0\n'), (
                'Linux closure rejects a successful script that performs no required work'
            )
            candidate = (ROOT / path).read_text()
            assert retains_work(path, baseline, candidate), (
                'Linux closure admits the current script only while its frozen work is retained'
            )
            for fragment in fragments:
                assert fragment in candidate, (
                    'Linux closure mutation controls reach the independently frozen operation'
                )
                damaged = '\n'.join(
                    'true # removed operation' if fragment in line else line
                    for line in candidate.splitlines()
                )
                assert not retains_work(path, baseline, damaged), (
                    'Linux closure rejects removal of acquisition, configure, build, '
                    'target, checkout, cleanup or provenance work'
                )
            damaged = candidate.replace('set -euo pipefail', 'set -uo pipefail')
            assert not retains_work(path, baseline, damaged), (
                'Linux closure rejects swallowed failures even when successful work is retained'
            )

        for path, changes in {
            'tools/ci/build-crysta.sh': (
                ('PLATFORM=linux-64 ;;', 'PLATFORM=osx-arm64 ;;'),
                (
                    'osx-arm64 | macOS-ARM64 | Darwin-arm64) PLATFORM=osx-arm64',
                    'osx-arm64 | macOS-ARM64 | Darwin-arm64) PLATFORM=linux-64',
                ),
                ('fetch --platform', 'check --platform'),
                ('printf \'%s\\n\' "$SHA"', 'printf \'%s\\n\' "unchecked"'),
                ('edi_producer_lock "$ROOT"', 'true'),
            ),
            'tools/ci/edi_native.py': (
                ("'linux-64': 'linux-64'", "'linux-64': 'osx-arm64'"),
                ("'osx-arm64': 'osx-arm64'", "'osx-arm64': 'linux-64'"),
                ('    prove_import()', '    pass'),
                ("'source_tree': git('rev-parse', 'HEAD^{tree}')", "'source_tree': 'unchecked'"),
                ('return table.get(host) or refuse', "return 'linux-64' or refuse"),
                ('def restore(', 'def unused_restore('),
            ),
        }.items():
            baseline = SHIPPED['execution_sources'][path]
            candidate = (ROOT / path).read_text()
            if path.endswith('.sh'):
                extension = baseline.replace(
                    'osx-arm64 | macOS-ARM64', 'osx-arm64 | osx-arm64-app | macOS-ARM64'
                )
            else:
                extension = baseline.replace(
                    "'osx-arm64': 'osx-arm64'}",
                    "'osx-arm64': 'osx-arm64', 'osx-arm64-app': 'osx-arm64'}",
                )
            assert extension != baseline and retains_work(path, baseline, extension), (
                'An added macOS alias is admitted in the original mapping layout too'
            )
            # Before: the script of 26.20. After: with the one line script-changes.diff names.
            named = {
                'tools/ci/edi_native.py': "    'tools/ci/compile_large.py',\n",
                'tools/ci/build-crysta.sh': (
                    '  [ -n "${CI:-}" ] || '
                    'python tools/ci/crysta_archives.py desk "$PLATFORM" >&2\n'
                ),
            }[path]
            assert candidate.count(named) == 1, (
                'The native build lists the step for the large files as an input, and only a desk '
                'downloads the archives of the pinned crysta commit'
            )
            unchanged = candidate.replace(named, '')
            retired = without_retired_app_aliases(path, unchanged)
            assert not any(alias in retired for alias in ('linux-64-app', 'osx-arm64-app')), (
                'The retirement control must remove both historical custom-platform aliases'
            )
            assert retains_work(path, baseline, retired), (
                'Removing only retired aliases must preserve canonical platform '
                'and qualification operations'
            )
            assert retains_work(path, baseline, unchanged), (
                'Canonical platforms preserve the frozen Linux mapping and qualification source'
            )
            assert not retains_work(path, baseline, 'true\n'), (
                'A macOS alias exemption cannot admit replacement of a qualification script'
            )
            for old, new in changes:
                assert old in candidate, (
                    'Platform extension controls reach the current protected operation'
                )
                sources[path] = candidate.replace(old, new)
                assert linux_closure_errors(SHIPPED, manifest, sources.__getitem__, event), (
                    'A macOS alias cannot hide reduced Linux mapping, acquisition, ownership, '
                    'provenance, import qualification or artifact restore work'
                )
                assert not retains_work(path, baseline, unchanged.replace(old, new)), (
                    'The platform source comparison itself rejects each reduced operation'
                )
            if path.endswith('.sh'):
                for line in (
                    named.replace('[ -n "${CI:-}" ] || ', ''),
                    named.replace(' >&2', ' >&2 || true'),
                    named.replace('"$PLATFORM"', 'linux-64'),
                ):
                    sources[path] = candidate.replace(named, line)
                    assert linux_closure_errors(SHIPPED, manifest, sources.__getitem__, event), (
                        'A CI job takes only the archive that was handed to it, and a desk its own'
                    )
            sources[path] = candidate

    assert linux_closure_errors(SHIPPED, manifest, sources.__getitem__, event), (
        'preserving a workflow task name cannot conceal a replaced '
        'dependency command or protected script'
    )


@pytest.mark.parametrize('child', ['build-crysta.sh', 'crysta-src.sh'])
@pytest.mark.parametrize('failure', [False, True])
@pytest.mark.parametrize(
    'scenario',
    [
        'fresh',
        'standalone-token',
        'inherited-valid',
        'inherited-missing-token',
        'inherited-wrong-token',
        'inherited-missing-owner',
        'inherited-wrong-owner',
        'foreign-lock',
    ],
)
def test_acquisition_children_preserve_proven_ownership_and_release(child, failure, scenario):
    path = 'tools/ci/' + child
    source = (ROOT / path).read_text()
    fault = (
        'python tools/ci/crysta_sdk.py fetch'
        if child == 'build-crysta.sh'
        else '/crysta_source_export.py'
    )
    rc, trace, outputs = observe(path, source, scenario, fault if failure else '')
    inherited = scenario == 'inherited-valid'
    standalone = scenario in {'fresh', 'standalone-token'}
    assert bool(rc) == (failure or not (inherited or standalone)), (
        'Acquisition children accept only a proven parent token or their own exclusive lock'
    )
    ownership = [call for call in trace if call.startswith('ownership ')]
    expected = (
        'ownership <1> <1> <1> <1>'
        if inherited
        else 'ownership <1> <1> <0> <0>'
        if scenario == 'standalone-token'
        else 'ownership <1> <0> <0> <0>'
    )
    assert ownership == ([expected] * len(ownership) if inherited or standalone else []), (
        'Each acquisition operation observes the owner file and exported token while running'
    )
    assert bool(ownership) == (inherited or standalone), (
        'An invalid inherited lock refuses before any acquisition operation executes'
    )
    assert dict(outputs)['producer-lock-retained'] == (not standalone), (
        'Each child releases its own lock on success and failure and retains the parent lock'
    )
    assert dict(outputs)['producer-owner-retained'] == (
        not standalone and scenario != 'inherited-missing-owner'
    ), 'Each child retains a foreign owner file on success or refusal'


@pytest.mark.parametrize(
    'damage', ['handoff-removed', 'export-removed', 'owner-removed', 'wrong-token', 'wrong-owner']
)
def test_linux_source_guard_refuses_current_producer_handoff_damage(damage):
    path = 'tools/ci/core-build.sh'
    candidate = (ROOT / path).read_text()
    line = next(
        line
        for line in candidate.splitlines()
        if line.startswith('export EDI_PRODUCER_LOCK_HELD=')
    )
    if damage == 'handoff-removed':
        replacement = 'true'
    elif damage == 'export-removed':
        replacement = line.replace('export ', '', 1)
    elif damage == 'owner-removed':
        replacement = line.split(';', 1)[0]
    elif damage == 'wrong-token':
        replacement = line + '; export EDI_PRODUCER_LOCK_HELD=wrong-token'
    else:
        replacement = line + '; printf wrong-owner >"$BUILD_LOCK/owner"'
    damaged = candidate.replace(line, replacement, 1)
    assert damaged != candidate, 'Ownership controls mutate the current producer handoff'
    assert not retains_work(path, SHIPPED['execution_sources'][path], damaged), (
        'The Linux execution guard rejects missing, unexported or mismatched ownership handoffs'
    )


MACOS_APP_TESTS = "The app group's Python tests (tests/integration/app)"


MOVED_GATES = [
    ('system', 'linux-64', None),
    ('system-macos', 'osx-arm64', None),
    ('app-wasm', 'linux-64', 'Check the parallel engine in the browser'),
    ('test-linux', 'linux-64', TWO_THREADS),
    ('test-linux', 'linux-64', "The app group's Python tests (tests/integration/app)"),
    ('test-macos', 'osx-arm64', "The app group's Python tests (tests/integration/app)"),
]
TWO_THREADS_JOB_DAMAGE = {
    'macos-runner': {'runs-on': 'macos-15'},
    'matrix': {'strategy': {'matrix': {'part': [1, 2]}}},
}


def moved_gate_required(workflow, event, target, *, release=False):
    key, platform, title = target
    cases = [
        (job, ctx)
        for name, job, ctx, actual in contexts(workflow, event, names=False, release=release)
        if name == key and actual == platform
    ]
    if not cases:
        return False
    reached = {}
    for job, context in cases:
        ctx = {
            **context,
            **{
                f'env.{key}': rendered(setting, context)
                for key, setting in job.get('env', {}).items()
            },
        }
        if (
            not expression(job.get('if'), ctx)
            or not prerequisites_ready(workflow, job, ctx)
            or expression(job.get('continue-on-error', False), ctx)
        ):
            return False
        if title:
            steps = [step for step in job.get('steps', []) if step.get('name') == title]
            if len(steps) != 1:
                return False
            step = steps[0]
            command = {
                TWO_THREADS: 'pixi run --skip-deps tsan-worker',
                "The app group's Python tests (tests/integration/app)": (
                    'pixi run --skip-deps group-app'
                ),
                'Check the parallel engine in the browser': (
                    'pixi run --skip-deps wasm-parallel-check '
                    '"$RUNNER_TEMP/edi-webapp-checks/parallel"'
                ),
            }[title]
            if not expression(step.get('if'), ctx):
                continue
            if expression(step.get('continue-on-error', False), ctx) or (
                step.get('run', '').strip() != command
            ):
                return False
        schedule = ctx['github.event.schedule']
        reached[schedule] = reached.get(schedule, 0) + 1
    if title:
        return reached == {ctx['github.event.schedule']: 1 for _, ctx in cases}
    return sum(reached.values()) == len(cases)


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
@pytest.mark.parametrize(
    'target',
    MOVED_GATES,
    ids=['system-linux', 'system-macos', 'wasm', 'tsan', 'app-python-linux', 'app-python-macos'],
)
def test_moved_gates_keep_every_required_full_run_and_reject_each_escape(event, target):
    workflow = document(ROOT / '.github/workflows/ci.yml')
    if 'macos_only' in workflow['jobs']['changes']['outputs']:
        check_moved_gate(workflow, event, target)
        return
    for release in (False, True) if event == 'workflow_dispatch' else (False,):
        expected = (
            event == 'schedule'
            or release
            or (event == 'push' and target[0] not in {'system', 'system-macos'})
        )
        assert moved_gate_required(workflow, event, target, release=release) == expected, (
            'Heavy checks are required on their nightly, release or push route'
        )
        if not expected:
            continue
        for damage in ('missing', 'skipped', 'advisory', 'wrong-command'):
            broken = copy.deepcopy(workflow)
            job = broken['jobs'][target[0]]
            title = target[2]
            node = (
                next(step for step in job['steps'] if step.get('name') == title) if title else job
            )
            if damage == 'missing':
                if title:
                    job['steps'].remove(node)
                else:
                    del broken['jobs'][target[0]]
            elif damage == 'skipped':
                node['if'] = 'false'
            elif damage == 'advisory':
                node['continue-on-error'] = True
            elif title:
                node['run'] = 'true'
            else:
                job['needs'] = ['absent-required-predecessor']
            assert not moved_gate_required(broken, event, target, release=release), (
                'Missing, skipped, advisory and empty full-run gates must refuse'
            )


def reaches_current_gate(jobs, event, key, title, route):
    job = jobs.get(key)
    if not job or job.get('continue-on-error') or set(job['needs']) - jobs.keys():
        return False
    if key == 'two-threads-linux' and (
        'matrix' in job.get('strategy', {})
        or self_hosted_runners(job) != [['github-hosted', 'Linux', 'X64']]
    ):
        return False
    producer = {
        'system': 'build-linux',
        'system-macos': 'build-macos',
        'test-linux': 'build-linux',
        'two-threads-linux': 'crysta-sdk',
        'test-macos': 'build-macos',
        'test-webassembly': 'build-webassembly',
    }[key]
    built = active(jobs[producer], event, **route)
    if not built or not active(job, event, **route):
        return False
    if not title:
        return True
    program = {
        'test-linux': 'group-app',
        'two-threads-linux': 'pixi run --skip-deps tsan-worker',
        'test-macos': 'group-app',
        'test-webassembly': 'wasm-parallel-check --ci-timing-only',
    }[key]
    if key == 'two-threads-linux':
        workers = Counter(
            job_key
            for job_key, candidate in jobs.items()
            for step in candidate.get('steps', [])
            if step.get('run', '').strip() == program
        )
        # The two shared matrix declarations are checked to be inactive by the build contract.
        if workers != {'test-linux': 1, 'test-macos': 1, key: 1}:
            return False
    steps = [step for step in job['steps'] if step.get('name') == title]
    bindings = {
        **route['bindings'],
        'env.APP_PLATFORM': 'Linux',
        'runner.os': 'macOS' if key == 'test-macos' else 'Linux',
    }
    outputs = {
        ('shard', 'app_tiers'): 'true',
        ('site', 'outcome'): 'success',
        ('build', 'outcome'): 'success',
        ('onboarding', 'outcome'): 'success',
    }
    return (
        len(steps) == 1
        and not steps[0].get('continue-on-error')
        and (
            steps[0].get('run', '').strip() == program
            if key == 'two-threads-linux'
            else program in steps[0].get('run', '')
        )
        and active(steps[0], event, outputs=outputs, bindings=bindings)
    )


def check_moved_gate(workflow, event, target):
    jobs = workflow['jobs']
    key, platform, title = target
    key = 'test-webassembly' if key == 'app-wasm' else key
    if key == 'test-linux' and title == TWO_THREADS:
        key = 'two-threads-linux'
    scheduled = event == 'schedule'
    fast = event in {'pull_request', 'push'}
    event = 'workflow_dispatch' if scheduled else event
    options = {'inputs.scheduled': scheduled, 'inputs.release': not (scheduled or fast)}
    macos_system = key == 'system-macos'
    if macos_system:
        options = {'inputs.macos_full': scheduled, 'inputs.release': not (scheduled or fast)}
        portable = ci_route(
            jobs,
            event,
            'dev' if event == 'pull_request' else '',
            ref='refs/heads/dev',
            bindings=options,
        )
        assert active(jobs[key], event, **portable) == scheduled, (
            'Portable system parts use the Linux system matrix except in the weekly macOS run'
        )
        if fast:
            return
        key, title = 'test-macos', MACOS_APP_TESTS
    route = ci_route(
        jobs,
        event,
        'dev' if event == 'pull_request' else '',
        ref='refs/heads/dev',
        bindings=options,
    )
    expected = not fast
    assert reaches_current_gate(jobs, event, key, title, route) == expected, (
        f'{key} must follow the fast, nightly, candidate and macOS full routes'
    )
    if expected:
        for damage in (
            'missing',
            'skipped',
            'advisory',
            'wrong-command',
            *(TWO_THREADS_JOB_DAMAGE if key == 'two-threads-linux' else ()),
        ):
            damaged = copy.deepcopy(jobs)
            job = damaged[key]
            node = next(s for s in job['steps'] if s.get('name') == title) if title else job
            if damage == 'missing':
                job['steps'].remove(node) if title else damaged.pop(key)
            elif damage == 'skipped':
                node['if'] = 'false'
            elif damage == 'advisory':
                node['continue-on-error'] = True
            elif damage in TWO_THREADS_JOB_DAMAGE:
                job.update(TWO_THREADS_JOB_DAMAGE[damage])
            elif title:
                node['run'] = 'true'
            else:
                job['needs'] = ['absent-required-predecessor']
            assert not reaches_current_gate(damaged, event, key, title, route), (
                f'{platform}: a {damage} gate cannot satisfy the full route'
            )


def without_retired_app_aliases(path, source):
    """An exact byte-only retirement control, independent of source normalization."""
    if path.endswith('.sh'):
        source = '\n'.join(
            line.replace('linux-64-app', 'linux-64').replace('osx-arm64-app', 'osx-arm64')
            if line.lstrip().startswith('#')
            else line
            for line in source.split('\n')
        )
        return (
            source
            .replace('linux-64 | linux-64-app | ', 'linux-64 | ')
            .replace('osx-arm64 | osx-arm64-app | ', 'osx-arm64 | ')
            .replace(
                "  osx-arm64-app) PLATFORM=osx-arm64 ;;  # the app environment's "
                'macOS platform (macOS 14)\n',
                '',
            )
        )
    return (
        source
        .replace("'linux-64-app': 'linux-64', ", '')
        .replace("    table |= {'osx-arm64-app': 'osx-arm64'}\n", '')
        .replace("'osx-arm64-app': 'osx-arm64', ", '')
    )


def test_workspace_platforms_use_unnamed_subdir_version_floors():
    manifest = tomllib.loads((ROOT / 'pixi.toml').read_text())
    platforms = manifest['workspace']['platforms']
    assert platforms.count('win-64') == 1, 'The workspace declares one unaliased Windows subdir'
    unix = [platform for platform in platforms if platform != 'win-64']
    assert len(unix) == 2 and all(isinstance(platform, dict) for platform in unix), (
        'The workspace declares one Linux and one macOS subdir with version floors'
    )
    assert sorted(unix, key=itemgetter('platform')) == [
        {'platform': 'linux-64', 'glibc': '2.34'},
        {'platform': 'osx-arm64', 'macos': '14.0'},
    ], 'Every environment must inherit the owner-declared unnamed subdir floors'
    assert 'platforms' not in manifest['feature']['app'], (
        'The app must inherit workspace platforms rather than select custom app platforms'
    )
    assert 'core-platforms' not in manifest['feature'], (
        'The retired core-platform selector must not override the common workspace subdirs'
    )


@pytest.mark.parametrize('path', ['tools/ci/build-crysta.sh', 'tools/ci/edi_native.py'])
@pytest.mark.parametrize('damage', ['linux-map', 'mac-map', 'qualification', 'refusal'])
def test_retired_aliases_do_not_exempt_canonical_sdk_or_qualification_work(path, damage):
    current = (ROOT / path).read_text()
    retired = without_retired_app_aliases(path, current)
    assert retired != current and retains_work(path, current, retired), (
        'Retiring only Linux and macOS app aliases preserves the current executable closure'
    )
    if path.endswith('.sh'):
        operations = {
            'linux-map': ('PLATFORM=linux-64 ;;', 'PLATFORM=osx-arm64 ;;'),
            'mac-map': ('PLATFORM=osx-arm64 ;;', 'PLATFORM=linux-64 ;;'),
            'qualification': ('fetch --platform', 'check --platform'),
            'refusal': ('>&2; exit 1 ;;', '>&2; exit 0 ;;'),
        }
    else:
        operations = {
            'linux-map': ("'linux-64': 'linux-64'", "'linux-64': 'osx-arm64'"),
            'mac-map': ("'osx-arm64': 'osx-arm64'", "'osx-arm64': 'linux-64'"),
            'qualification': ('    prove_import()', '    pass'),
            'refusal': ('return table.get(host) or refuse', "return 'linux-64' or refuse"),
        }
    old, new = operations[damage]
    assert old in retired, (
        'The alias-retirement control must reach its canonical protected operation'
    )
    assert not retains_work(path, current, retired.replace(old, new, 1)), (
        'Retiring app aliases must not admit changed canonical maps, '
        'missing qualification or lost refusal'
    )


def test_catalogue_task_additions_cannot_replace_or_reorder_existing_work():
    # Before: the additions to a task of October 2026. After: those to the task of release 26.20.
    expected = task_commands(SHIPPED['files']['pixi.toml'], 'default')['cli-projects']
    actual = task_commands((ROOT / 'pixi.toml').read_text(encoding='utf-8'), 'default')[
        'cli-projects'
    ]
    assert expected != actual and named_task_change(actual, expected), (
        'The task has its named additions and keeps every original check'
    )
    *before, (name, command, settings) = actual
    damaged = [
        [*actual, ('extra', 'true', {})],
        [('extra', 'true', {}), *actual],
        [*before, (name, command.replace('tools/checks/cli_projects.py', 'true'), settings)],
        [
            *before,
            (name, command.replace('python tools/checks/collection_names.py && ', ''), settings),
        ],
        [*before, (name, command.replace('fit_quality.py --check && ', ''), settings)],
        [*before, (name, command.replace('python-reference.py --check && ', ''), settings)],
        [*before, (name, command + ' || true', settings)],
        [*before, (name, command, {'SKIP': '1'})],
        before,
    ]
    for candidate in damaged:
        assert not named_task_change(candidate, expected), (
            'An addition cannot hide removed, reordered, swallowed or replaced work'
        )


def test_a_named_script_change_admits_no_other_line():
    for path in (
        'tools/ci/build-crysta.sh',
        'tools/ci/cpp-test.sh',
        'tools/ci/crysta_sdk.py',
        'tools/ci/edi_native.py',
    ):
        accepted = SHIPPED['execution_sources'][path]
        actual = (ROOT / path).read_text(encoding='utf-8')
        assert named_script_change(path, accepted, actual), (
            f'The script differs from release 26.20 as script-changes.diff shows: {path}'
        )
        last = actual.rstrip('\n').rsplit('\n', 1)[0]
        for damaged in ('', last, actual + 'true\n', accepted):
            assert not named_script_change(path, accepted, damaged), (
                f'Any other change to the script is noticed: {path}'
            )
