"""The reshaped cadence retains the independently shipped platform execution policy."""

from __future__ import annotations

import ast
import copy
import hashlib
import json
import re
import tomllib
from collections import Counter
from functools import cache
from operator import itemgetter
from pathlib import Path

import pytest
import yaml

from tests.fixtures.ci_cadence.identity_migrations import (
    MIGRATIONS,
    PUBLIC_BOOTSTRAP_INPUTS,
    PUBLIC_BOOTSTRAP_REPLACEMENTS,
    RECORDED,
    RECORDED_SUCCESSORS,
    SCAN_DELIVERY_NODES,
    SDK_SCRATCH_MIGRATIONS,
)
from tests.fixtures.ci_cadence.inventory import identity, native_cases
from tests.fixtures.e09_t75_workflow import active, ci_route, expression_value
from tests.integration.py.ci_runner_contract import self_hosted_runners
from tests.system.py.ci_execution_contract import (
    contexts,
    prerequisites_ready,
    render,
    run_settings,
    value,
)
from tests.system.py.ci_script_execution import (
    REVIEWED,
    accepted_sources,
    observe,
    retains_work,
)
from tests.system.py.ci_shipped_cadence import (
    CATALOGUE_CHECKS,
    cadence_errors,
    catalogue_task_extension,
    invoke_step,
    linux_closure_errors,
    linux_gate_errors,
    linux_step_tasks,
    suite_steps,
)

ROOT = Path(__file__).resolve().parents[3]
BASE = json.loads((ROOT / 'tests/fixtures/ci_cadence/baseline.json').read_text())
POLICY = ROOT / 'tests/test-groups.json'
EXPECTED = json.loads((ROOT / 'tests/fixtures/ci_cadence/policy.json').read_text())


def document(path):
    return yaml.safe_load(path.read_text())


@cache
def collected_nodes():
    measured = [
        identity(line.split('\t', 1)[1])
        for line in (ROOT / 'tests/per-pr-runtimes.tsv').read_text().splitlines()
        if line and not line.startswith('#')
    ]
    # The table no longer lists the native unit cases: their source declares them.
    return tuple(dict.fromkeys(measured + native_cases(ROOT)))


def nodes():
    return list(collected_nodes())


def nodes_beside(required):
    """Every node of the files that hold the required ones: a group selects by path alone."""
    files = {node.split('::')[0] for node in required}
    return [node for node in collected_nodes() if node.split('::')[0] in files]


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


# Skips added on purpose since then, as many as each file may hold.
WASM_KIT = "pytest.skip('real catalogue backend parity belongs to app WebAssembly qualification')"
AFFINITY = (
    "pytest.mark.skipif(not hasattr(os, 'sched_getaffinity') or not shutil.which('taskset'), "
    "reason='requires a Linux scheduler affinity mask')"
)
EIGHT_CPUS = "pytest.skip('exercising the app choice of eight needs eight admitted CPUs')"
REVIEWED_SKIPS = {
    # Both cases need the compiled browser command line, which only the browser job has.
    'tests/system/py/test_e04_t11_wasm_fit.py': [WASM_KIT],
    # Pinning a process to one CPU exists on Linux only, and the Linux app parts run the case.
    # The batch of eight fits also needs a machine with eight CPUs.
    'tests/system/py/test_scan_app_execution.py': [AFFINITY, EIGHT_CPUS],
}


def reviewed_nonexecution(path):
    return [
        nonexecution_identity(
            ast.dump(ast.parse(call, mode='eval').body, include_attributes=False, show_empty=True)
        )
        for call in REVIEWED_SKIPS.get(path, [])
    ]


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
            original = {node for node in BASE['nodes'] if node.startswith(path + '::')}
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
            tree = ast.parse(file.read_text())
            calls = Counter(
                nonexecution_identity(ast.dump(node, include_attributes=False, show_empty=True))
                for node in ast.walk(tree)
                if isinstance(node, ast.Call) and ast.unparse(node.func) in NONEXECUTION_FUNCTIONS
            )
            added = calls - Counter([
                *frozen_nonexecution(source),
                *reviewed_nonexecution(source),
            ])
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


SHIPPED = json.loads((ROOT / 'tests/fixtures/ci_cadence/shipped-policy.json').read_text())


ACCEPTED = SHIPPED | {'execution_sources': accepted_sources(SHIPPED['execution_sources'])}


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


@pytest.mark.parametrize('tool', ['cutover.py', 'snapshot.py', 'spdx.py'])
def test_bootstrap_migrations_refuse_each_missing_tool_witness(tool):
    # All retired aliases share this contract, proven above. Exercise each distinct
    # missing-successor class once instead of repeating identical inventory walks.
    groups = json.loads(POLICY.read_text())['groups']
    required = PUBLIC_BOOTSTRAP_REPLACEMENTS
    inventory = nodes_beside(required)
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
        if old not in {*PUBLIC_BOOTSTRAP_INPUTS, *SDK_SCRATCH_MIGRATIONS, *RECORDED}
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
    ],
)
def test_inventory_migration_refuses_every_dropped_successor(retired):
    groups = json.loads(POLICY.read_text())['groups']
    required = migrated_inventory([retired])
    inventory = nodes_beside(required)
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
def test_each_recorded_successor_is_required_by_ordinary_execution(group):
    groups = json.loads(POLICY.read_text())['groups']
    selected = set(expand(groups[group], nodes()) + expand(groups['app'], nodes()))
    recorded = [case for entry in RECORDED_SUCCESSORS for case in entry['cases']]
    assert len(recorded) == len(set(recorded)) and not set(recorded) & set(nodes()), (
        'A case is recorded as replaced once, and only when it is gone'
    )
    for entry in RECORDED_SUCCESSORS:
        assert entry['reason'] and entry['successors'], (
            'Each replaced case names why it went and what replaced it'
        )
        required = migrated_inventory(entry['cases'][:1])
        assert required == entry['successors'] and set(required) <= selected, (
            f'Every successor runs in the ordinary groups: {sorted(set(required) - selected)}'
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
        'tests/system/py/test_tutorial_recipe_native_states.py',
        # Beside the tiers: each holds a case near or over five seconds.
        'tests/test_bond_rules.py',
        'tests/test_fullprof_calibration_interchange.py',
        'tests/test_linked_scan_refit.py',
        'tests/test_undo_fit_restores_intensities.py',
        'tests/test_undo_sequence_restores_replaced_rows.py',
    }
    # pytest collects a check file only by its name, which core-tests.sh gives it.
    checks = {'tests/fixtures/symmetry_mode_fitting/check_phase_profile_roundtrip.py'}
    assert set(paths) == set(old) | slow | added | checks | set(approved['nightly_additions']), (
        'The shipped nightly cohorts and the named nightly supplements remain explicit'
    )
    assert len(paths) == len(set(paths)), 'Nightly paths are unique'
    collected = {n.split('::')[0] for n in nodes()}
    assert set(paths) - slow - checks <= collected, (
        'Ordinary nightly Python tests retain their per-test inventory'
    )
    assert all(
        (ROOT / path).is_file() and path in (ROOT / 'tools/ci/core-tests.sh').read_text()
        for path in checks
    ), 'The core tests name each nightly check file, which ordinary collection leaves out'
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
        if event == 'workflow_dispatch':
            assert reaches_current_gate(jobs, event, 'test-macos', MACOS_APP_TESTS, route), (
                'The weekly full run and candidate both execute their selected macOS app cases'
            )
        job, expected = jobs['system-macos'], weekly
    else:
        job, expected = jobs['system'], event == 'workflow_dispatch'
    assert active(job, event, **route) == expected, (
        'The system tier runs on Linux in the full routes and on macOS in the weekly one only'
    )
    if expected:
        parts = job['strategy']['matrix']['part']
        count, tier = 24, 'system'
        assert parts == list(range(1, count + 1)), (
            'The complete numbered system matrix runs each part of its platform once'
        )
        assert (job['env']['SYSTEM_PARTS'], job['env']['SYSTEM_TIER']) == (count, tier), (
            'Each system shard receives the correct partition count and test tier'
        )
        check_system_invocation(
            tmp_path, workflow, job, route['bindings'], count, tier, macos=macos
        )


def check_system_invocation(tmp_path, workflow, job, bindings, count, tier, *, macos=False):
    step = next(s for s in job['steps'] if 'system-tests-part ' in s.get('run', ''))
    ctx = {
        **bindings,
        'matrix.part': count,
        'runner.os': 'macOS' if macos or tier == 'all' else 'Linux',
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
def test_shipped_cadence_gate_reaches_each_execution_escape(tmp_path, damage):
    baseline = yaml.safe_load(SHIPPED['files']['.github/workflows/ci.yml'])
    assert not cadence_errors(
        tmp_path, baseline, baseline, 'schedule', 'linux-64', BASE['repo']
    ), 'cadence mutation controls begin at independently accepted executable main policy'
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


def lost_step_tasks(accepted, actual):
    return {
        title: sorted(set(tasks) - actual.get(title, set()))
        for title, tasks in accepted.items()
        if set(tasks) - actual.get(title, set())
    }


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
def test_linux_keeps_frozen_groups_and_gate_commands(event):
    workflow = document(ROOT / '.github/workflows/ci.yml')
    accepted = json.loads((ROOT / 'tests/fixtures/ci_cadence/linux-step-tasks.json').read_text())
    night = linux_step_tasks(workflow, 'workflow_dispatch', scheduled=True)
    if event in {'pull_request', 'push'}:
        here = linux_step_tasks(workflow, event)
        assert {'Build the native code once (core-build, then edi_tests in the same tree)'} <= {
            *here
        }, 'The fast route builds the native code (ADR-0147)'
        later = {title: tasks | here.get(title, set()) for title, tasks in night.items()}
        assert not lost_step_tasks(accepted[event], later), (
            'Every step the fast route leaves out runs its tasks at night'
        )
        return
    for release in (False, True) if event == 'workflow_dispatch' else (False,):
        actual = linux_step_tasks(
            workflow, 'workflow_dispatch', release=release, scheduled=event == 'schedule'
        )
        required = accepted['release' if release else event]
        assert not lost_step_tasks(required, actual), (
            'A full run keeps every accepted Linux step and each task it runs: '
            f'{lost_step_tasks(required, actual)}'
        )


@pytest.mark.parametrize(
    'damage', ['missing', 'no-op', 'swallowed', 'skipped', 'advisory-step', 'advisory-job']
)
def test_linux_step_tasks_notice_each_way_a_step_stops_running(damage):
    workflow = document(ROOT / '.github/workflows/ci.yml')
    title = 'Runtime-manifest equality audit'
    accepted = {title: ['per-pr-audit']}
    assert not lost_step_tasks(accepted, linux_step_tasks(workflow, 'workflow_dispatch')), (
        'The control starts from a step the full run reaches'
    )
    jobs = [
        j
        for j in workflow['jobs'].values()
        if any(s.get('name') == title for s in j.get('steps', []))
    ]
    for job in jobs:
        step = next(s for s in job['steps'] if s.get('name') == title)
        if damage == 'missing':
            job['steps'] = [s for s in job['steps'] if s is not step]
        elif damage == 'no-op':
            step['run'] = 'true'
        elif damage == 'swallowed':
            step['run'] += ' || true'
        elif damage == 'skipped':
            step['if'] = '${{ false }}'
        elif damage == 'advisory-step':
            step['continue-on-error'] = True
        else:
            job['continue-on-error'] = True
    assert lost_step_tasks(accepted, linux_step_tasks(workflow, 'workflow_dispatch')) == {
        title: ['per-pr-audit']
    }, 'A step that is gone, empty, swallowed, skipped or advisory no longer counts as run'


@pytest.mark.parametrize('event', ['pull_request', 'push', 'schedule', 'workflow_dispatch'])
def test_linux_task_closure_cannot_reduce_the_frozen_execution(event):
    assert not linux_closure_errors(
        ACCEPTED, (ROOT / 'pixi.toml').read_text(), lambda path: (ROOT / path).read_text(), event
    ), (
        'accepted Linux task dependencies and previously protected source '
        'closures remain executable on every declared event'
    )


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
    title = (
        'cppcheck'
        if BASE['repo'] == 'crysta'
        else 'Static policy checks (weakref, tutorial exclusions, generated regions)'
    )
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


@pytest.mark.parametrize('path', sorted(REVIEWED))
def test_each_reviewed_script_still_performs_the_shipped_operations(path):
    entry = REVIEWED[path]
    shipped = SHIPPED['execution_sources'][path]

    def body(source):
        return '\n'.join(x for x in source.splitlines() if not x.lstrip().startswith('#'))

    assert entry['reason'] and entry['source'] != shipped, (
        'A script is recorded only when it was replaced, with the reason'
    )
    for before, after in entry['operations'].items():
        assert before in body(shipped) and after in body(entry['source']), (
            f'{path}: the shipped operation {before} is still performed, as {after}'
        )


SCRIPT_OPERATIONS = {
    'tools/ci/crysta-source.sh': (
        'crysta_sdk.py" pins "$ROOT/pixi.toml"',
        'echo "$SHA"',
        'echo "sha=$SHA" >>"$GITHUB_OUTPUT"',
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
        'crysta_source_export.py" "$CRYSTA_SRC"',
        'crysta_source_tree.py" check',
        'crysta_source_receipt.py" "$CRYSTA_SRC"',
        'printf \'%s\\n\' "$SHA"',
    ),
}


@pytest.mark.parametrize('path', sorted(SCRIPT_OPERATIONS))
def test_linux_source_guard_refuses_each_removed_script_operation(path):
    fragments = SCRIPT_OPERATIONS[path]
    baseline = ACCEPTED['execution_sources'][path]
    assert retains_work(
        path,
        baseline,
        baseline if path.endswith('crysta-source.sh') else '# changed comment\n' + baseline,
    ), 'Linux closure retains the frozen helper and admits comment-only edits to observed scripts'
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


@pytest.mark.parametrize('event', ['pull_request', 'push'])
@pytest.mark.parametrize('damage', ['task-no-op', 'task-dependency', 'source-no-op'])
def test_linux_source_guard_reaches_task_and_script_replacement(event, damage):
    manifest = SHIPPED['files']['pixi.toml']
    sources = dict(ACCEPTED['execution_sources'])
    assert not linux_closure_errors(ACCEPTED, manifest, sources.__getitem__, event), (
        'task/source controls begin at the accepted executable closure'
    )
    task = 'cpp-cppcheck' if BASE['repo'] == 'crysta' else 'weakref-policy'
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
            baseline = ACCEPTED['execution_sources'][path]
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
            retired = without_retired_app_aliases(path, candidate)
            assert not any(alias in retired for alias in ('linux-64-app', 'osx-arm64-app')), (
                'The retirement control must remove both historical custom-platform aliases'
            )
            assert retains_work(path, baseline, retired), (
                'Removing only retired aliases must preserve canonical platform '
                'and qualification operations'
            )
            assert retains_work(path, baseline, candidate), (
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
                assert linux_closure_errors(ACCEPTED, manifest, sources.__getitem__, event), (
                    'A macOS alias cannot hide reduced Linux mapping, acquisition, ownership, '
                    'provenance, import qualification or artifact restore work'
                )
                assert not retains_work(path, baseline, sources[path]), (
                    'The platform source comparison itself rejects each reduced operation'
                )
            sources[path] = candidate

    assert linux_closure_errors(ACCEPTED, manifest, sources.__getitem__, event), (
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
    assert not retains_work(path, ACCEPTED['execution_sources'][path], damaged), (
        'The Linux execution guard rejects missing, unexported or mismatched ownership handoffs'
    )


MACOS_APP_TESTS = "The app group's Python tests (tests/integration/app)"


MOVED_GATES = [
    ('system', 'linux-64', None),
    ('system-macos', 'osx-arm64', None),
    ('app-wasm', 'linux-64', 'Check the parallel engine in the browser'),
    ('test-linux', 'linux-64', 'The two-thread witness (ThreadSanitizer)'),
    ('test-linux', 'linux-64', "The app group's Python tests (tests/integration/app)"),
    ('test-macos', 'osx-arm64', "The app group's Python tests (tests/integration/app)"),
]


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
                'The two-thread witness (ThreadSanitizer)': 'pixi run --skip-deps tsan-worker',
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
    producer = {
        'system': 'build-linux',
        'system-macos': 'build-macos',
        'test-linux': 'build-linux',
        'test-macos': 'build-macos',
        'test-webassembly': 'build-webassembly',
    }[key]
    built = active(jobs[producer], event, **route)
    if not built or not active(job, event, **route):
        return False
    if not title:
        return True
    program = {
        'test-linux': 'tsan-worker' if 'ThreadSanitizer' in title else 'group-app',
        'test-macos': 'group-app',
        'test-webassembly': 'wasm-parallel-check --ci-timing-only',
    }[key]
    steps = [step for step in job['steps'] if step.get('name') == title]
    bindings = {
        **route['bindings'],
        'env.APP_PLATFORM': 'Linux',
        'runner.os': 'macOS' if key == 'test-macos' else 'Linux',
    }
    outputs = {
        ('shard', 'app_tiers'): 'true',
        ('shard', 'tsan'): 'true',
        ('site', 'outcome'): 'success',
        ('build', 'outcome'): 'success',
        ('onboarding', 'outcome'): 'success',
    }
    return (
        len(steps) == 1
        and not steps[0].get('continue-on-error')
        and program in steps[0].get('run', '')
        and active(steps[0], event, outputs=outputs, bindings=bindings)
    )


def check_moved_gate(workflow, event, target):
    jobs = workflow['jobs']
    key, platform, title = target
    key = 'test-webassembly' if key == 'app-wasm' else key
    scheduled = event == 'schedule'
    fast = event in {'pull_request', 'push'}
    event = 'workflow_dispatch' if scheduled else event
    options = {'inputs.scheduled': scheduled, 'inputs.release': not (scheduled or fast)}
    expected = not fast
    if key == 'system-macos':
        # The weekly full macOS run holds the system tier; the candidate has it on Linux only.
        options = {'inputs.macos_full': scheduled, 'inputs.release': not (scheduled or fast)}
        check_gate_route(jobs, event, ('test-macos', platform, MACOS_APP_TESTS), options, expected)
        expected = scheduled
    check_gate_route(jobs, event, (key, platform, title), options, expected)


def check_gate_route(jobs, event, target, options, expected):
    key, platform, title = target
    route = ci_route(
        jobs,
        event,
        'dev' if event == 'pull_request' else '',
        ref='refs/heads/dev',
        bindings=options,
    )
    assert reaches_current_gate(jobs, event, key, title, route) == expected, (
        f'{key} must follow the fast, nightly, candidate and macOS full routes'
    )
    if expected:
        for damage in ('missing', 'skipped', 'advisory', 'wrong-command'):
            damaged = copy.deepcopy(jobs)
            job = damaged[key]
            node = next(s for s in job['steps'] if s.get('name') == title) if title else job
            if damage == 'missing':
                job['steps'].remove(node) if title else damaged.pop(key)
            elif damage == 'skipped':
                node['if'] = 'false'
            elif damage == 'advisory':
                node['continue-on-error'] = True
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
    old = 'python tools/dev/example_metadata.py --check && python tools/checks/cli_projects.py'
    new = CATALOGUE_CHECKS
    expected = [('core-build', 'build-core', {}), ('cli-projects', old, {})]
    actual = [('core-build', 'build-core', {}), ('cli-projects', new, {})]
    assert catalogue_task_extension(actual, expected), (
        'The catalogue task adds its checks while retaining every original dependency'
    )
    prepared = [('onboarding-probes', 'build-probes', {}), *actual[:1], *actual]
    assert catalogue_task_extension(prepared, expected), (
        'Named preparation and a repeated dependency run before the shipped commands'
    )
    damaged = [
        actual[1:],
        actual[::-1],
        actual + [('extra', 'true', {})],
        actual + [('onboarding-probes', 'build-probes', {})],
        None,
        [actual[0], ('cli-projects', new.replace('cli_projects.py', 'true'), {})],
        [actual[0], ('cli-projects', new.replace('fit_quality.py --check && ', ''), {})],
        [actual[0], ('cli-projects', new + ' || true', {})],
        [('core-build', 'true', {}), actual[1]],
        [actual[0], ('cli-projects', new, {'SKIP': '1'})],
    ]
    for candidate in damaged:
        assert not catalogue_task_extension(candidate, expected), (
            'The catalogue extension cannot hide removed, reordered, swallowed or replaced work'
        )
