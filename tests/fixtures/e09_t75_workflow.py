"""Bounded Actions condition seam: supported atoms only, no invented reachability."""

import ast
import json
import math
import os
import re
import subprocess
import tempfile
from functools import lru_cache
from pathlib import Path

import yaml

from tests.fixtures.native_process import environment_bash

STORE_ACTION = './.github/actions/store'
CRYSTA_SDK_CACHE_PREFIX = 'ccache3-crysta-sdk-'
RETIRED_CRYSTA_CACHE_PREFIX = 'ccache2-crysta-'
ARCHIVE_PRODUCERS = ('build-linux', 'build-macos')
ARCHIVE_OUTPUTS = ('app_archive', 'moc_archive')

MACOS_PLAN = {
    'nightly_run': 'nightly_run',
    'macos_build': 'build',
    'macos_app': 'app',
    'macos_static': 'static',
}


def load_workflow(path):
    text = path.read_text(encoding='utf-8')
    if hasattr(yaml, 'CSafeLoader'):
        return yaml.load(text, Loader=yaml.CSafeLoader)
    return yaml.safe_load(text)


def artifact_options(step):
    """The upload name and caller inputs, including uploads through checked store."""
    action = step.get('uses', '')
    inputs = step.get('with', {})
    if action.startswith('actions/upload-artifact@'):
        return inputs
    if action == STORE_ACTION and inputs.get('artifact'):
        return {**inputs, 'name': inputs['artifact']}
    return {}


def local_action_steps(steps, root, parents=()):
    """Walk the workflow's actual local composite calls as well as its direct steps."""
    for step in steps:
        yield step
        action = step.get('uses', '')
        if not action.startswith('./'):
            continue
        assert action not in parents, 'Local composite actions cannot call themselves'
        paths = [root / action / name for name in ('action.yml', 'action.yaml')]
        path = next((path for path in paths if path.is_file()), None)
        assert path, f'The workflow must resolve the local action {action}'
        runs = load_workflow(path)['runs']
        if runs['using'] == 'composite':
            yield from local_action_steps(runs['steps'], root, (*parents, action))


def event_ref(event):
    return 'refs/pull/75/merge' if event == 'pull_request' else 'refs/heads/main'


def condition_text(node):
    value = node.get('if', 'success()')
    value = str(value).lower() if isinstance(value, bool) else unwrap_expression(value)
    if not re.search(r'\b(?:success|failure|cancelled|always)\(\)', value):
        value = f'success() && ({value})'
    return value


def active(node, event, ref=None, outputs=None, states=None, **context):
    # A job probe assumes its declared prerequisites succeeded unless the
    # scenario explicitly supplies a different result. An undeclared needs
    # reference still fails the bounded expression evaluator.
    needs = node.get('needs', [])
    if isinstance(needs, str):
        needs = [needs]
    states = dict.fromkeys(needs, 'success') | (states or {})
    return bool(expression_value(condition_text(node), event, ref, outputs, states, **context))


def archive_step_context(producer, context, evaluate, outcomes=None):
    """Replay the archive steps, assuming unlisted build work succeeded."""
    needs = producer.get('needs', [])
    if isinstance(needs, str):
        needs = [needs]
    mode = context.get('needs.changes.outputs.mode')
    run_app = mode == 'full' or (
        mode == 'fast' and context.get('needs.changes.outputs.fast_app') == 'true'
    )
    platform = producer['env']['APP_PLATFORM']
    preceding = {
        **{f'needs.{need}.result': 'success' for need in needs},
        **{name: value for name, value in context.items() if not name.startswith('steps.')},
        'runner.os': platform,
        'env.APP_PLATFORM': platform,
        'success()': not (context.get('failure()') or context.get('cancelled()')),
        'steps.inputs.outputs.run': str(run_app).lower(),
    }
    if not evaluate(condition_text(producer), preceding):
        return preceding
    stages = {
        'apphost',
        'observer',
        'app-artifact',
        'app-archive',
        'static-list',
        'moc',
        'moc-archive',
    }
    for step in producer['steps']:
        ident = step.get('id')
        if ident not in stages:
            continue
        if evaluate(condition_text(step), preceding):
            outcome = (outcomes or {}).get(ident, 'success')
        else:
            # A route that omits an upload has no receipt to pass to the readers.
            outcome = '' if ident in {'app-archive', 'moc-archive'} else 'skipped'
        conclusion = (
            'success' if outcome == 'failure' and step.get('continue-on-error') else outcome
        )
        preceding[f'steps.{ident}.outcome'] = outcome
        preceding[f'steps.{ident}.conclusion'] = conclusion
        if conclusion == 'failure':
            preceding.update({'success()': False, 'failure()': True})
    return preceding


def archive_expression(source, context):
    # Missing step status is meaningful inside this scoped archive replay.
    bindings = dict.fromkeys(re.findall(r'steps\.[\w-]+\.(?:outcome|conclusion)\b', source), '')
    return expression_value(
        source,
        context['github.event_name'],
        context['github.ref'],
        states={'earlier': 'failure' if context.get('failure()') else 'success'},
        cancelled=context.get('cancelled()', False),
        bindings=bindings | context,
    )


@lru_cache(maxsize=1)
def source_ci_jobs():
    return load_workflow(Path(__file__).resolve().parents[2] / '.github/workflows/ci.yml')['jobs']


def archive_receipts(expression, states, context, jobs):
    receipts = {}
    for name in ARCHIVE_PRODUCERS:
        if name not in states:
            continue
        prefix = f'needs.{name}.outputs.'
        queried = [
            output
            for output in ARCHIVE_OUTPUTS
            if prefix + output in expression and prefix + output not in context
        ]
        if not queried:
            continue
        workflow_jobs = source_ci_jobs() if jobs is None else jobs
        producer = workflow_jobs.get(name, {})
        declared = producer.get('outputs', {})
        receipts.update(dict.fromkeys((prefix + output for output in queried), ''))
        if states[name] != 'success' or not any(output in declared for output in queried):
            continue
        if jobs is None:
            plan = ci_route(
                workflow_jobs,
                context['github.event_name'],
                context['github.base_ref'],
                ref=context['github.ref'],
                bindings={key: item for key, item in context.items() if key.startswith('inputs.')},
            )
            context = plan['bindings'] | context
        steps = archive_step_context(producer, context, archive_expression)
        for output in queried:
            if output in declared:
                receipts[prefix + output] = archive_expression(declared[output], steps)
    return receipts


def archive_downloads(jobs, producer):
    """Find downloads bound to this producer, even when a reader loses its dependency."""
    bindings = {'app_archive': 'app_attempt', 'moc_archive': 'moc_artifact'}
    downloads = {receipt: {} for receipt in bindings}
    for name, job in jobs.items():
        for step in job.get('steps', []):
            if not step.get('uses', '').startswith('actions/download-artifact@'):
                continue
            artifact = step.get('with', {}).get('name', '')
            env = job.get('env', {}) | step.get('env', {})
            artifact = re.sub(
                r'\$\{\{\s*env\.([\w-]+)\s*\}\}', lambda m, env=env: env.get(m[1], ''), artifact
            )
            for receipt, binding in bindings.items():
                if re.search(
                    r'\$\{\{\s*' + re.escape(f'needs.{producer}.outputs.{binding}') + r'\s*\}\}',
                    artifact,
                ):
                    needs = job.get('needs', [])
                    assert producer in ([needs] if isinstance(needs, str) else needs), (
                        f'{name} must depend on {producer} to download its {receipt}'
                    )
                    downloads[receipt].setdefault(name, []).append(step)
    return downloads


def archive_readers(jobs, producer):
    downloads = archive_downloads(jobs, producer)
    return {receipt: set(readers) for receipt, readers in downloads.items()}


def selector_archive_guard(reader, downloads):
    steps = reader['steps']
    (guard,) = [step for step in steps if step.get('name') == 'The Linux app must be there']
    assert all(steps.index(guard) < steps.index(download) for download in downloads), (
        'The selector must diagnose a missing app archive before trying to fetch it'
    )
    assert guard.get('shell') == 'bash' and not guard.get('continue-on-error'), (
        'The selector guard must run before checkout and stop the job if it fails'
    )
    return guard


def archive_download_context(reader, route, *, app_selected):
    needs = reader.get('needs', [])
    if isinstance(needs, str):
        needs = [needs]
    platform = reader['env']['APP_PLATFORM']
    # A red producer is a needs result. Earlier steps in the reader have succeeded.
    return {
        **{f'needs.{need}.result': 'success' for need in needs},
        **{name: value for name, value in route.items() if not name.startswith('steps.')},
        'runner.os': platform,
        'env.APP_PLATFORM': platform,
        'success()': True,
        'failure()': False,
        'steps.inputs.outputs.run': str(app_selected).lower(),
        'steps.shard.outputs.app': str(app_selected).lower(),
    }


def download_attempts(steps):
    downloads = [step for step in steps if step.get('uses') == 'actions/download-artifact@v4']
    assert len(downloads) == 3, 'One artifact has one initial download and two retries'
    first, second, final = downloads
    first_failed = "steps.first.outcome == 'failure'"
    second_failed = first_failed + " && steps.second.outcome == 'failure'"
    assert (first.get('id'), second.get('id')) == ('first', 'second'), (
        'Retry conditions refer to the actual attempted downloads'
    )
    for attempt, condition in zip(downloads, (None, first_failed, second_failed), strict=True):
        assert (unwrap_expression(attempt['if']) if 'if' in attempt else None) == condition, (
            'Each retry runs only after all earlier downloads failed'
        )
        assert bool(attempt.get('continue-on-error')) == (attempt is not final), (
            'Earlier failures permit a retry and final download failure fails the action'
        )
    for preceding, following, delay, condition in (
        (first, second, 20, first_failed),
        (second, final, 60, second_failed),
    ):
        pause = steps[steps.index(preceding) + 1 : steps.index(following)]
        assert len(pause) == 1 and pause[0].get('run') == f'sleep {delay}', (
            'Retries allow the just-published artifact to become downloadable'
        )
        assert unwrap_expression(pause[0].get('if')) == condition, (
            'Retry delays are skipped once the download succeeds'
        )
    return downloads


def unwrap_expression(value):
    return str(value).strip().removeprefix('${{').removesuffix('}}').strip()


def render_workflow_string(value, event, *, bindings):
    """Expand workflow string expressions against an explicit replay context."""

    def resolve(match):
        atom = match[1].strip()
        result = (
            bindings[atom]
            if atom in bindings
            else expression_value(atom, event, bindings=bindings)
        )
        return str(result).lower() if isinstance(result, bool) else str(result)

    rendered = re.sub(r'\$\{\{(.*?)\}\}', resolve, value, flags=re.DOTALL)
    assert '${{' not in rendered, 'A replayed workflow string must resolve every expression'
    return rendered


def macos_plan_outputs(replay_app_from=''):
    """The normal planner receipt or the receipt from the replay-only branch."""
    if replay_app_from:
        return {('macos-plan', 'nightly_run'): 'false'}
    return {('macos-plan', step_output): 'true' for step_output in MACOS_PLAN.values()}


CADENCE_PLAN = {
    'mode': ('cadence', 'mode'),
    'test_cadence': ('cadence', 'test_cadence'),
    'macos_cadence': ('cadence', 'macos_cadence'),
    'macos_only': ('cadence', 'macos_only'),
    'cif': ('cadence', 'cif'),
    'static_macos': ('shards', 'static_macOS'),
    'static_windows': ('shards', 'static_Windows'),
    'fast_crysta': ('fast-crysta', 'run'),
    **{f'fast_{group}': ('fast-inputs', group) for group in ('core', 'cli', 'app', 'lessons')},
}


def changes_outputs(event, base_ref, status, outputs, replay_app_from):
    """Project the named changes outputs from this scenario's predecessor."""
    if status != 'success':
        return dict.fromkeys((*MACOS_PLAN, *CADENCE_PLAN, 'full', 'crysta_checks'), '')
    receipt = macos_plan_outputs(replay_app_from) | (outputs or {})
    return {
        **{name: receipt.get(('macos-plan', key), '') for name, key in MACOS_PLAN.items()},
        'full': str(event != 'pull_request' or base_ref != 'dev').lower(),
        'crysta_checks': str(receipt.get(('dev-crysta-inputs', 'run')) != 'false').lower(),
        **{name: receipt[key] for name, key in CADENCE_PLAN.items() if key in receipt},
    }


def expression_value(  # noqa: PLR0913 - each keyword is one workflow context input
    value,
    event,
    ref=None,
    outputs=None,
    states=None,
    *,
    core_only=False,
    replay_app_from='',
    component='docs',
    repository='enhantica/edi',
    fork=False,
    repository_private=False,
    cancelled=False,
    wasm_build=False,
    prerelease=False,
    bindings=None,
    base_ref='',
    head_ref='',
    jobs=None,
):
    if event != 'workflow_dispatch':
        replay_app_from = ''
    ref = event_ref(event) if ref is None else ref
    value = unwrap_expression(value)
    value = re.sub(
        r"contains\(fromJSON\((needs\.plan\.outputs\.rows)\), '([\w-]+)'\)",
        lambda match: str(match[2] in json.loads((bindings or {})[match[1]])),
        value,
    )
    # Resolve only the declared ref-prefix call; other calls and unresolved
    # arguments remain in the AST and fail the bounded grammar below.
    value = re.sub(
        r"""(?<![\w.])startsWith\(\s*github\.ref\s*,\s*(['"])([^'"\\]*)\1\s*\)""",
        lambda match: str(ref.casefold().startswith(match[2].casefold())).lower(),
        value,
    )
    # Unknown atoms refuse instead of pretending the workflow executed them.
    values = {
        'github.event_name': event,
        'github.base_ref': base_ref,
        'github.head_ref': head_ref,
        'github.event.pull_request.base.ref': base_ref,
        'github.event.pull_request.head.ref': head_ref,
        'github.event.release.prerelease': prerelease,
        'inputs.core_only': core_only,
        'inputs.replay_app_from': replay_app_from,
        'inputs.qualify_app_cases': False,
        'inputs.pr_cadence': False,
        'inputs.release': False,
        'inputs.macos_full': False,
        'inputs.static_capture': False,
        'inputs.scheduled': False,
        'inputs.weekly': False,
        'inputs.component': component,
        'needs.changes.outputs.wasm_build': str(wasm_build).lower(),
        'github.repository': repository,
        'github.event.repository.private': repository_private,
        'github.event.pull_request.head.repo.fork': fork if event == 'pull_request' else '',
        'github.event.pull_request.head.repo.full_name': ('outside/edi' if fork else repository)
        if event == 'pull_request'
        else '',
        'github.ref': ref,
        'github.ref_type': 'tag' if ref.startswith('refs/tags/') else 'branch',
        'github.event.schedule': '17 3 * * *' if event == 'schedule' else '',
        'needs.edi-verification.outputs.paired': 'true' if event == 'pull_request' else 'false',
    }
    for (ident, key), item in (outputs or {}).items():
        values[
            'steps.' + ident + ('.' if key in {'outcome', 'conclusion'} else '.outputs.') + key
        ] = item
    for ident, item in (states or {}).items():
        values['needs.' + ident + '.result'] = item
    if 'changes' in (states or {}):
        preceding = changes_outputs(event, base_ref, states['changes'], outputs, replay_app_from)
        values.update({f'needs.changes.outputs.{key}': item for key, item in preceding.items()})
    values.update(bindings or {})
    if 'changes' in (states or {}) and states['changes'] != 'success':
        for name in values:
            if name.startswith('needs.changes.outputs.'):
                values[name] = ''
    if '_archive' in value:
        archive_context = values | {'cancelled()': cancelled}
        values.update(archive_receipts(value, states or {}, archive_context, jobs))
    for name, item in values.items():
        value = re.sub(r'\b' + re.escape(name) + r'\b', repr(item), value)
    for name, item in [
        ('cancelled', cancelled),
        ('success', not cancelled and all(s == 'success' for s in (states or {}).values())),
        ('failure', any(s == 'failure' for s in (states or {}).values())),
        ('always', True),
    ]:
        value = value.replace(name + '()', str(item))
    value = value.replace('&&', ' and ').replace('||', ' or ')
    value = re.sub(r'!(?!=)', ' not ', value)
    value = re.sub(r'\btrue\b', 'True', value)
    value = re.sub(r'\bfalse\b', 'False', value)
    try:
        parsed = ast.parse(f'({value.strip()})', mode='eval')
    except SyntaxError as error:
        message = ' workflow condition is outside the bounded supported shape'
        raise AssertionError(message) from error
    assert all(
        isinstance(
            n,
            (
                ast.Expression,
                ast.BoolOp,
                ast.And,
                ast.Or,
                ast.UnaryOp,
                ast.Not,
                ast.Compare,
                ast.Eq,
                ast.NotEq,
                ast.Constant,
            ),
        )
        for n in ast.walk(parsed)
    ), ' workflow condition must be resolved from the actual event and preceding outputs'
    return condition_value(parsed.body)


def condition_value(node):
    """GitHub's documented loose equality; unsupported AST atoms still refuse."""
    if isinstance(node, ast.Constant):
        return node.value
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, ast.Not):
        return not condition_value(node.operand)
    if isinstance(node, ast.BoolOp):
        for item in node.values:
            value = condition_value(item)
            if bool(value) == isinstance(node.op, ast.Or):
                return value
        return value
    if isinstance(node, ast.Compare):
        left = condition_value(node.left)
        for operator, right_node in zip(node.ops, node.comparators, strict=True):
            right = condition_value(right_node)
            equal = actions_equal(left, right)
            if equal != isinstance(operator, ast.Eq):
                return False
            left = right
        return True
    raise AssertionError('workflow condition atom must belong to the bounded declared grammar')


def actions_equal(left, right):
    if isinstance(left, str) and isinstance(right, str):
        return left.casefold() == right.casefold()
    if type(left) is type(right):
        return left == right

    def number(value):
        if value is None or (isinstance(value, str) and not value):
            return 0
        if isinstance(value, (bool, int, float)):
            return float(value)
        try:
            parsed = json.loads(value)
        except (ValueError, TypeError):
            return math.nan
        return float(parsed) if type(parsed) in {int, float} else math.nan

    return number(left) == number(right)


def reached(node, event, ref=None, outputs=None, states=None, **context):
    assert active(node, event, ref, outputs, states, **context), (
        ' required workflow route must execute under its real job and step conditions'
    )
    assert not node.get('continue-on-error'), ' required workflow failure must propagate'


def workflow_cwd(job, step, repo, resolve):
    value = step.get(
        'working-directory', job.get('defaults', {}).get('run', {}).get('working-directory', '.')
    )
    value = resolve(value)
    assert '${{' not in value, ' working directory must resolve the actual workflow expression'
    path = Path(value)
    path = path if path.is_absolute() else repo / path
    assert path.resolve() == repo.resolve(), (
        ' bounded replay cannot silently repair a foreign workflow working directory'
    )
    return path


def workflow_env(job, step, base, resolve):
    env = {
        **base,
        **{k: resolve(v) for k, v in job.get('env', {}).items()},
        **{k: resolve(v) for k, v in step.get('env', {}).items()},
    }
    assert all('${{' not in str(v) for v in env.values()), (
        ' workflow environment must resolve each actual expression'
    )
    assert all(
        env.get(k) == v for k, v in base.items() if k.startswith('GITHUB_') and k != 'GITHUB_TOKEN'
    ), ' workflow environment cannot override independently observed GitHub event coordinates'
    return env


def crysta_plan(producer, root, *, event, ref, inputs=None):
    """Run the actual Crysta planner with the supplied caller and event context."""
    step = next(step for step in producer['steps'] if step.get('id') == 'plan')
    defaults = {'${{ inputs.crysta-sha }}': 'a' * 40, **(inputs or {})}
    with tempfile.TemporaryDirectory() as directory:
        output = Path(directory) / 'outputs'
        subprocess.run(
            [environment_bash(), '-e', '-c', step['run']],
            cwd=root,
            env={
                **os.environ,
                **{name: defaults[binding] for name, binding in step['env'].items()},
                'GITHUB_EVENT_NAME': event,
                'GITHUB_REF': ref,
                'GITHUB_OUTPUT': str(output),
            },
            check=True,
            capture_output=True,
            timeout=10,
        )
        return dict(line.split('=', 1) for line in output.read_text().splitlines())


def resolve_runner_matrix(job, producer, *, resolver=None, event='push', bindings=None):
    """Resolve runner rows from the bounded workflow inputs and checked planner."""
    matrix = job.get('strategy', {}).get('matrix', {})
    include = matrix.get('include')
    if not isinstance(include, str):
        return job
    expression = re.fullmatch(
        r'fromJSON\((needs\.changes\.outputs\.[\w-]+|inputs\.(?:linux-only|macos) .+)\)',
        unwrap_expression(include),
    )
    if expression:
        rows = json.loads(expression_value(expression[1], event, bindings=bindings))
        assert isinstance(rows, list) and rows, 'A CI matrix must emit concrete runner rows'
        return {**job, 'strategy': {**job['strategy'], 'matrix': {**matrix, 'include': rows}}}
    if include == '${{ fromJSON(needs.resolve.outputs.build) }}':
        assert resolver, 'SDK runner rows must come from the requested platform planner'
        rows = unwrap_expression(resolver['outputs']['build'])
        assert re.fullmatch(r"inputs\.linux-only && '[^']+' \|\| '[^']+'", rows), (
            'The pin owner controls the SDK build matrix'
        )
        only_linux = (bindings or {}).get('inputs.linux-only', False)
        bound = {**(bindings or {}), 'inputs.linux-only': only_linux}
        rows = json.loads(expression_value(rows, event, bindings=bound))
        return {**job, 'strategy': {**job['strategy'], 'matrix': {**matrix, 'include': rows}}}
    shard_matrix = re.fullmatch(
        r'fromJSON\(needs\.plan\.outputs\.(python_full|macos_full|asan)\)',
        unwrap_expression(include),
    )
    if shard_matrix:
        output = shard_matrix[1]
        assert producer and producer['outputs'][output] == (
            '${{ steps.plan.outputs.' + output + ' }}'
        ), 'Full test shards must come from the workflow planner'
        runner = job.get('runs-on')
        if output == 'asan':
            rows = json.loads(
                crysta_plan(
                    producer,
                    Path(__file__).resolve().parents[2],
                    event='schedule',
                    ref='refs/heads/main',
                )[output]
            )
            job = {**job, 'strategy': {**job['strategy'], 'matrix': {**matrix, 'include': rows}}}
        else:
            assert isinstance(runner, str) and '${{' not in runner, (
                'A full test matrix uses one fixed runner'
            )
        return job
    assert include == '${{ fromJSON(needs.plan.outputs.performance) }}', (
        'A generated runner matrix must use a reviewed workflow producer'
    )
    assert producer and producer['outputs']['performance'] == (
        '${{ steps.plan.outputs.performance }}'
    ), 'Performance runners must come from the declared planner step'
    script = next(step['run'] for step in producer['steps'] if step.get('id') == 'plan')
    rows = []
    for line in script.splitlines():
        if line.strip().startswith('performance='):
            literal = re.fullmatch(r"performance='(.*)'", line.strip())
            assert literal, 'Planner runner alternatives must be inspectable literal JSON'
            rows.extend(json.loads(literal[1]))
    assert rows and 'echo "performance=$performance"' in script, (
        'Every declared performance runner must be emitted by the planner'
    )
    return {**job, 'strategy': {**job['strategy'], 'matrix': {**matrix, 'include': rows}}}


CI_ROUTES = (
    ('pull_request', 'dev'),
    ('pull_request', 'main'),
    ('push', ''),
    ('schedule', ''),
    ('workflow_dispatch', ''),
)


@lru_cache(maxsize=32)
def cadence_receipt(script, ref, inputs):
    with tempfile.TemporaryDirectory() as directory:
        output = Path(directory) / 'outputs'
        subprocess.run(
            [environment_bash(), '-e', '-c', script],
            env={**os.environ, **dict(inputs), 'GITHUB_REF': ref, 'GITHUB_OUTPUT': str(output)},
            check=True,
            capture_output=True,
            text=True,
            timeout=5,
        )
        return dict(line.split('=', 1) for line in output.read_text().splitlines())


def ci_route(jobs, event, base_ref='', *, ref=None, bindings=None):
    """Evaluate the changes outputs at the selected source and target."""
    head_ref = {'dev': 'task-branch', 'main': 'dev'}.get(base_ref, '')
    context = {'base_ref': base_ref, 'head_ref': head_ref}
    if event == 'workflow_dispatch':
        context['ref'] = 'refs/heads/dev'
    if ref is not None:
        context['ref'] = ref
    declared = jobs.get('changes', {}).get('outputs', {})
    outputs = macos_plan_outputs()
    outputs['dev-crysta-inputs', 'run'] = 'true'
    values = {
        f'needs.changes.outputs.{key}': str(
            expression_value(declared[key], event, outputs=outputs, **context)
        ).lower()
        if key in {'full', 'crysta_checks'}
        else expression_value(declared[key], event, outputs=outputs, **context)
        for key in (
            'full',
            'platforms',
            'nightly_run',
            'macos_build',
            'macos_app',
            'macos_static',
            'crysta_checks',
        )
        if key in declared
    }
    if 'mode' in declared:
        steps = jobs['changes']['steps']
        cadence = next(step for step in steps if step.get('id') == 'cadence')
        if 'macos_cadence' in declared:
            inputs = []
            for name, expression in cadence['env'].items():
                result = expression_value(expression, event, **context, bindings=bindings)
                inputs.append((name, str(result).lower() if isinstance(result, bool) else result))
            receipt = cadence_receipt(
                cadence['run'], context.get('ref', event_ref(event)), tuple(inputs)
            )
            outputs.update({('cadence', key): value for key, value in receipt.items()})
            outputs['shards', 'static_macOS'] = '0'
            outputs['shards', 'static_Windows'] = '0'
        else:
            mode = expression_value(cadence['env']['MODE'], event, **context, bindings=bindings)
            outputs['cadence', 'mode'] = mode
            outputs['cadence', 'test_cadence'] = (
                'night'
                if mode == 'full' and not (bindings or {}).get('inputs.pr_cadence', False)
                else 'pr'
            )
        for name, key in CADENCE_PLAN.items():
            if name in declared and key in outputs:
                values[f'needs.changes.outputs.{name}'] = expression_value(
                    declared[name], event, outputs=outputs, **context
                )
        for group in ('core', 'cli', 'app', 'lessons', 'crysta'):
            values[f'needs.changes.outputs.fast_{group}'] = 'true'
    return {**context, 'bindings': values | (bindings or {}), 'jobs': jobs}


def ci_jobs(jobs, event='push', base_ref=''):
    route = ci_route(jobs, event, base_ref)
    observed = {}
    for name, job in jobs.items():
        resolved = resolve_runner_matrix(
            job, jobs.get('plan'), event=event, bindings=route['bindings']
        )
        inputs = job.get('with', {})
        if isinstance(inputs.get('linux-only'), str):
            linux_only = expression_value(inputs['linux-only'], event, **route)
            resolved = {**resolved, 'with': {**inputs, 'linux-only': linux_only}}
        observed[name] = resolved
    return observed


def expanded_jobs(document, root, stack=()):
    """Observe every local reusable workflow; an opaque or cyclic call cannot prove scope."""
    assert isinstance(document, dict) and isinstance(document.get('jobs'), dict), (
        'A workflow observation requires declared jobs'
    )
    result = []
    for name, job in document['jobs'].items():
        assert isinstance(job, dict), 'A workflow job must be a mapping'
        result.append((name, job))
        reference = job.get('uses')
        if reference is None:
            continue
        path = Path(reference)
        assert str(reference).startswith('./.github/workflows/') and '..' not in path.parts, (
            'An opaque reusable workflow cannot prove its runner or token boundary'
        )
        assert reference not in stack, 'A cyclic reusable workflow cannot prove its boundary'
        target = Path(root) / path
        assert target.is_file(), 'A reusable workflow must exist before its boundary is observed'
        child = load_workflow(target)
        result.extend(
            (name + '/' + key, value)
            for key, value in expanded_jobs(child, root, (*stack, reference))
        )
    return result


def require_reporting_step(node, producer=None, *, event='push', outputs=None, bindings=None):
    """Independent checks report after unrelated reds, requiring only their real input."""
    assert not node.get('continue-on-error'), 'A reporting check must retain its red conclusion'
    for earlier in ('success', 'failure', 'skipped'):
        for outcome in ('success', 'failure', 'skipped'):
            selected = dict(outputs or {})
            if producer is not None:
                selected[producer, 'outcome'] = outcome
            for cancelled in (False, True):
                expected = not cancelled and (producer is None or outcome == 'success')
                assert (
                    active(
                        node,
                        event,
                        outputs=selected,
                        states={'earlier': earlier},
                        cancelled=cancelled,
                        bindings=bindings,
                    )
                    == expected
                ), (
                    'An independent check runs after unrelated failures, requires its actual '
                    'producer, stops on cancellation and keeps failures gating'
                )
