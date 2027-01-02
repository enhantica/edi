"""ADR-0121 platform fan-out, table authority and report delivery."""

import io
import json
import os
import re
import runpy
import shlex
import shutil
import subprocess
import sys
import tomllib
from collections import Counter, defaultdict
from contextlib import redirect_stdout
from functools import cache
from pathlib import Path
from types import SimpleNamespace

import pytest

from tests.fixtures.e09_t75_workflow import active, artifact_options, ci_route, load_workflow
from tests.fixtures.native_process import environment_bash
from tests.system.py.ci_execution_contract import render
from tools.ci import app_test_shard, ci_shard, core_durations, qt_tier, run_report

ROOT = Path(__file__).resolve().parents[3]
TABLE = Path('tools/ci/ci-shards.json')
PLATFORMS = ('Linux', 'macOS', 'Windows', 'WebAssembly')
WORKFLOW = ROOT / '.github/workflows'
REPORT = 'tools/ci/run_report.py'


def _workflow(name):
    return load_workflow(WORKFLOW / name)['jobs']


def _needs(job):
    needs = job.get('needs', [])
    return {needs} if isinstance(needs, str) else set(needs)


def _first_step(job, predicate):
    return next((step for step in job.get('steps', []) if predicate(step)), None)


def _matrix_key(expression):
    match = re.fullmatch(
        r'\$\{\{\s*fromJSON\(needs\.([\w-]+)\.outputs\.([\w-]+)\)\s*\}\}', expression
    )
    assert match, 'Shard fan-out must consume a named output of its actual planning job'
    return match.groups()


def _planned_matrix(jobs, expression, directory, counts, outputs, *, cadence='pr'):
    producer, output = _matrix_key(expression)
    binding = jobs[producer]['outputs'][output]
    step_id = re.fullmatch(r'\$\{\{\s*steps\.([\w-]+)\.outputs\.([\w-]+)\s*\}\}', binding)
    assert step_id, 'Shard fan-out must receive its output from an executed planner step'
    key = (producer, step_id[1])
    if key not in outputs:
        outputs[key] = _planner_outputs(jobs[producer], step_id[1], directory, counts, cadence)
    values = outputs[key]
    assert step_id[2] in values, 'The planner must emit the matrix consumed by the shard job'
    return json.loads(values[step_id[2]])


def _planner_outputs(producer, step_id, directory, counts, cadence='pr'):
    step = _first_step(producer, lambda item: item.get('id') == step_id)
    assert step, 'The workflow must declare the step that produces the shard matrix'

    tools = directory / 'tools'
    tools.mkdir(exist_ok=True)
    shutil.copytree(ROOT / 'tools/ci', tools / 'ci', dirs_exist_ok=True)
    groups = Path('tests/test-groups.json')
    (directory / groups.parent).mkdir(exist_ok=True)
    shutil.copy2(ROOT / groups, directory / groups)
    table = json.loads((ROOT / TABLE).read_text(encoding='utf-8'))
    (directory / TABLE).write_text(
        json.dumps({
            **table,
            'shards': counts.get('shards', counts),
            **{key: value for key, value in counts.items() if key != 'shards' and key in table},
        }),
        encoding='utf-8',
    )
    output_path = directory / 'outputs'
    output_path.unlink(missing_ok=True)
    inputs = {
        '${{ inputs.crysta-sha }}': 'a' * 40,
        '${{ inputs.set }}': 'round',
        '${{ inputs.linux-only }}': 'false',
        '${{ github.event_name }}': 'push',
        '${{ github.sha }}': 'b' * 40,
        '${{ steps.inputs.outputs.run }}': 'true',
        '${{ needs.changes.outputs.full }}': 'true',
    }
    env = {
        **os.environ,
        **{
            key: inputs.get(value, value if '${{' not in value else '')
            for key, value in step.get('env', {}).items()
        },
        'CADENCE': cadence,
        'MACOS_CADENCE': 'pr',
        'GITHUB_EVENT_NAME': 'push',
        'GITHUB_WORKSPACE': str(directory),
        'GITHUB_OUTPUT': str(output_path),
    }
    result = subprocess.run(
        [environment_bash(), '-e', '-c', step['run']],
        cwd=directory,
        env=env,
        capture_output=True,
        text=True,
        timeout=5,
        check=False,
    )
    assert result.returncode == 0 and output_path.is_file(), (
        f'The shard planner must run with only its checked-out inputs: {result.stderr}'
    )
    return dict(
        line.split('=', 1)
        for line in output_path.read_text(encoding='utf-8').splitlines()
        if '=' in line
    )


def _render(text, row):
    return re.sub(
        r'\$\{\{\s*matrix\.([\w-]+)\s*\}\}',
        lambda match: str(row.get(match[1], match[0])),
        text,
    )


def _rows(jobs, job, directory, counts, outputs):
    matrix = job.get('strategy', {}).get('matrix', {})
    if isinstance(matrix, str):
        matrix = _planned_matrix(jobs, matrix, directory, counts, outputs)
    if 'include' in matrix:
        rows = matrix['include']
        return (
            _planned_matrix(jobs, rows, directory, counts, outputs)
            if isinstance(rows, str)
            else rows
        )
    if 'shard' in matrix:
        axis = matrix['shard']
        if isinstance(axis, str):
            axis = _planned_matrix(jobs, axis, directory, counts, outputs)
        return [{'shard': part} for part in axis]
    return [{}]


def _platform_stages(jobs, directory, counts):
    """Resolve the actual display names used by GitHub as report identities."""
    stages = {platform: {} for platform in counts}
    outputs = {}
    for key, job in jobs.items():
        name = job.get('name', key)
        role = name.split(' · ', 1)[0].lower()
        role = {'test': 'tests', 'shard': 'tests'}.get(role, role)
        if role not in {'build', 'tests', 'static', 'report'}:
            continue
        for row in _rows(jobs, job, directory, counts, outputs):
            title = _render(name, row)
            fields = title.split(' · ')
            if len(fields) >= 2 and fields[1] in stages:
                stages[fields[1]].setdefault(role, []).append((key, title, job, row))
    return stages


def _counts():
    return json.loads((ROOT / TABLE).read_text(encoding='utf-8'))['shards']


def _restored_artifacts(job, row, producer, build):
    outputs = {
        '${{ needs.' + producer + '.outputs.' + key + ' }}': value
        for key, value in build.get('outputs', {}).items()
    }
    return {
        _render(outputs.get(name, name), row)
        for step in job['steps']
        if step.get('uses', '').startswith('actions/download-artifact@')
        if (name := step.get('with', {}).get('name'))
    }


def _app_builds_again(step):
    program = step.get('run', '').replace('\\\n', ' ')
    configure_only = str(step.get('env', {}).get('EDI_APP_CONFIGURE_ONLY')) == '1'
    for line in program.splitlines():
        if re.search(r'\bapp-build\b(?!-)', line) and not configure_only:
            return True
        if re.search(r'\bapp-windows-build\.py\b', line) and '--configure-only' not in line:
            return True
    return False


def _require_moc_handoff(name, job, producer, build, uploads):
    output = build.get('outputs', {}).get('moc_artifact')
    assert output and output in uploads, (
        f'{producer} must expose its generated moc upload to static checks'
    )
    assert job.get('env', {}).get('MOC_ARTIFACT') == (
        '${{ needs.' + producer + '.outputs.moc_artifact }}'
    ), f'{name} must use the generated moc files from its own platform build'
    download = _first_step(
        job,
        lambda step: (
            step.get('uses', '').startswith('actions/download-artifact@')
            and step.get('with', {}).get('name') == '${{ env.MOC_ARTIFACT }}'
        ),
    )
    restore = _first_step(
        job, lambda step: 'tools/ci/moc_artifact.py restore' in step.get('run', '')
    )
    path = download.get('with', {}).get('path') if download else None
    assert (
        path
        and restore
        and path in restore['run'].split()
        and job['steps'].index(download) < job['steps'].index(restore)
    ), f'{name} must download the platform moc files before restoring them for analysis'


@pytest.mark.parametrize('platform', PLATFORMS)
def test_edi_platforms_have_the_same_build_test_static_report_graph(platform, tmp_path):
    jobs = _workflow('ci.yml')
    stages = _platform_stages(jobs, tmp_path, _counts())
    assert set(stages) == set(PLATFORMS), 'The shard table must cover every supported edi platform'
    roles = stages[platform]
    expected_roles = {'build', 'tests', 'report'}
    if platform != 'macOS':
        expected_roles.add('static')
    assert roles.keys() == expected_roles, (
        f'{platform} needs a build, its selected tests and static checks, and a report'
    )
    assert len(roles['build']) == 1, f'{platform} must build and upload once'
    producer, _, build, row = roles['build'][0]
    uploads = {
        _render(options['name'], row)
        for step in build['steps']
        if (options := artifact_options(step)).get('name')
    }
    assert uploads, f'{platform} build must upload an artifact for its consumers'
    checks = [*roles['tests'], *roles.get('static', [])]
    check_keys = {key for key, _, _, _ in checks}
    static_keys = {key for key, _, _, _ in roles.get('static', [])}
    for key, name, job, row in checks:
        is_static = key in static_keys
        needs = _needs(job)
        expected = set() if is_static and platform == 'WebAssembly' else {producer}
        assert needs & ({producer} | check_keys) == expected, (
            f'{name} must run independently of peers and wait for its platform build when needed'
        )
        if is_static and platform == 'WebAssembly':
            assert _first_step(
                job, lambda step: 'tools/ci/wasm_static.py' in step.get('run', '')
            ), 'The WebAssembly static sibling must check browser sources'
        elif is_static:
            _require_moc_handoff(name, job, producer, build, uploads)
        else:
            restores = _restored_artifacts(job, row, producer, build)
            assert restores & uploads or any(
                step.get('uses') == './.github/actions/edi-native' for step in job['steps']
            ), f'{name} must restore its platform build artifact'
        assert not any(_app_builds_again(step) for step in job['steps']), (
            f'{name} can restore or configure the built app without invoking another app build'
        )
        assert not job.get('continue-on-error'), f'{name} must retain failure conclusions'
    assert all(
        job['strategy'].get('fail-fast') is False for _, _, job, _ in checks if 'strategy' in job
    ), f'{platform} test and static shard failures must leave every sibling running'


@pytest.mark.parametrize('platform', PLATFORMS)
def test_edi_shard_fanout_follows_changed_counts_in_the_one_table(platform, tmp_path):
    jobs = _workflow('ci.yml')
    counts = _counts()
    route = ci_route(jobs, 'workflow_dispatch')
    for total in (counts[platform], counts[platform] + 1):
        roles = _platform_stages(jobs, tmp_path, {**counts, platform: total})[platform]
        shards = roles.get('tests', [])
        parts = [title.rsplit(' · ', 1)[-1] for _, title, _, _ in shards]
        assert sorted(parts) == sorted(f'{part}/{total}' for part in range(1, total + 1)), (
            f'{platform} must instantiate each shard in the actual table-backed matrix'
        )
        producer, _, _, _ = roles['build'][0]
        for key in {key for key, _, _, _ in shards}:
            assert active(jobs[key], 'workflow_dispatch', **route), (
                f'{platform} must run its table-backed shards after a successful build'
            )
            assert not active(
                jobs[key], 'workflow_dispatch', states={producer: 'skipped'}, **route
            ), f'{platform} must keep its shards out of a run without a build'


def _step_environment(step, context):
    return {key: render(val, context) for key, val in step.get('env', {}).items()}


def _active_parts(step, event, parts):
    condition = str(step.get('if', ''))

    @cache
    def runs(bindings):
        return active(step, event, bindings=dict(bindings))

    return {
        outer
        for outer, row in parts.items()
        if runs(tuple((key, value) for key, value in row.items() if key in condition))
    }


SHARD_CLI_RECORDER = r"""
python3() {
    if [[ "$1" != tools/ci/ci_shard.py ]]; then
        echo "Unexpected shard selector command: $*" >&2
        return 2
    fi
    shift
    local key="$*"
    local -a lines
    mapfile -t lines < "$SHARD_CACHE/${key//\//-}" || return 2
    printf '%s\n' "${lines[@]}"
}
"""


def _record_shard_cli(root, arguments):
    output = io.StringIO()
    with redirect_stdout(output):
        result = ci_shard.main(list(arguments))
    assert result == 0, 'The real shard CLI accepts the workflow arguments'
    (root / ' '.join(arguments).replace('/', '-')).write_text(output.getvalue(), encoding='utf-8')


def _linux_selector_matrix(root, jobs, job, cadence):
    producer, output = _matrix_key(job['strategy']['matrix']['shard'])
    match = re.fullmatch(
        r'\$\{\{\s*steps\.([\w-]+)\.outputs\.([\w-]+)\s*\}\}',
        jobs[producer]['outputs'][output],
    )
    assert match, 'The Linux matrix must come from the workflow planner'
    step = _first_step(jobs[producer], lambda item: item.get('id') == match[1])
    assert step, 'The workflow must run the matrix producer'
    for platform in PLATFORMS:
        selected = 'pr' if platform == 'macOS' else cadence
        _record_shard_cli(root, ('matrix', platform, selected))
        _record_shard_cli(root, ('static', platform))
        _record_shard_cli(root, ('static-matrix', platform))
    receipt = root / 'matrix'
    script = f'export SHARD_CACHE={shlex.quote(root.as_posix())}\n{SHARD_CLI_RECORDER}\n'
    result = subprocess.run(
        [environment_bash(), '-e', '-c', script + step['run']],
        cwd=ROOT,
        env=dict(
            os.environ, CADENCE=cadence, MACOS_CADENCE='pr', APART='', GITHUB_OUTPUT=str(receipt)
        ),
        capture_output=True,
        text=True,
        timeout=5,
        check=False,
    )
    assert result.returncode == 0, f'The workflow must write its matrices: {result.stderr}'
    outputs = dict(line.split('=', 1) for line in receipt.read_text().splitlines())
    return json.loads(outputs[match[2]])


def _record_shard_steps(root, cadence, matrix, core):
    """Cache the real CLI outputs for the shell step's exact argument lists."""
    plan = ci_shard.plan
    table = ci_shard.table()

    @cache
    def planned(platform, selected_cadence, qt):
        return plan(table, platform, selected_cadence, qt=qt)

    with pytest.MonkeyPatch.context() as monkeypatch:
        monkeypatch.setattr(
            ci_shard,
            'plan',
            lambda _table, platform, cadence, *, qt=True: planned(platform, cadence, qt),
        )
        for outer in matrix:
            _record_shard_cli(root, ('steps', 'Linux', outer, cadence, core))


def _linux_selection_jobs(tmp_path_factory):
    jobs = _workflow('ci.yml')
    job = jobs['test-linux']
    shard = _first_step(job, lambda step: step.get('id') == 'shard')
    scenarios = {}
    for cadence, event, base in [
        ('night', 'workflow_dispatch', ''),
        ('pr', 'pull_request', 'dev'),
    ]:
        bindings = {'inputs.scheduled': cadence == 'night'}
        context = ci_route(jobs, event, base, bindings=bindings)['bindings']
        assert context['needs.changes.outputs.test_cadence'] == cadence, (
            'The actual workflow must choose the requested Linux cadence'
        )
        root = tmp_path_factory.mktemp('actual_linux_selectors')
        matrix = _linux_selector_matrix(root, jobs, job, cadence)
        # The planner also hears whether the run has core tests, from the step's own environment.
        step_env = _step_environment(shard, context)
        _record_shard_steps(root, cadence, matrix, step_env['CORE'])
        commands = [
            f'export SHARD_CACHE={shlex.quote(root.as_posix())}',
            SHARD_CLI_RECORDER,
        ]
        for outer in matrix:
            row = context | {'matrix.shard': outer}
            env = {
                key: render(job['env'][key], row)
                for key in ('APP_PLATFORM', 'SHARD', 'CI_CADENCE')
            }
            # Run the actual workflow fragment. Each output set has its own file.
            receipt = root / ('part-' + outer.replace('/', '-'))
            commands.extend((
                'export '
                + ' '.join(
                    f'{key}={shlex.quote(val)}'
                    for key, val in (env | step_env | {'GITHUB_OUTPUT': str(receipt)}).items()
                ),
                shard['run'],
            ))
        result = subprocess.run(
            [environment_bash(), '-e', '-c', '\n'.join(commands)],
            cwd=ROOT,
            capture_output=True,
            text=True,
            timeout=60,
            check=False,
        )
        assert result.returncode == 0, (
            f'The Linux workflow step must select its shards: {result.stderr}'
        )
        scenarios[cadence] = {
            outer: context
            | {
                'matrix.shard': outer,
                'runner.os': 'Linux',
                'env.APP_PLATFORM': 'Linux',
                'env.CI_CADENCE': cadence,
                'github.workspace': str(root),
                'steps.build.outcome': 'success',
                'steps.onboarding.outcome': 'success',
                'steps.apphost.outcome': 'success',
            }
            | {
                f'steps.shard.outputs.{key}': val
                for key, val in (
                    line.split('=', 1)
                    for line in (root / ('part-' + outer.replace('/', '-')))
                    .read_text()
                    .splitlines()
                )
            }
            for outer in matrix
        }
    return job, scenarios


def _app_inventory():
    """Read the app IDs and timings once, without parsing unrelated runtime rows."""
    config = json.loads((ROOT / 'tools/ci/test-durations.json').read_text(encoding='utf-8'))
    bank = ROOT / config['bank']
    nodes = set()
    timings, setup = {}, {}
    data = bank.read_bytes()
    for match in re.finditer(rb'\t(tests/(?:integration|system)/app/[^\r\n]+)', data):
        start = data.rfind(b'\n', 0, match.start()) + 1
        seconds = data[start : match.start()]
        node = match[1].decode()
        if seconds.startswith(b'# module-cost:'):
            setup[node] = float(seconds.removeprefix(b'# module-cost:').strip())
        elif b'\t' not in seconds and '.py::' in node:
            nodes.add(node)
            if not seconds.startswith(b'UNMEASURED:'):
                timings[node] = float(seconds)
    return sorted(nodes), timings, setup


CORE_SYSTEM_FILES = {
    # Retiered system checks explicitly retained by the core job for fast PR coverage.
    'tests/system/py/test_runtime_publication_reuse.py',
    'tests/system/py/test_phase_scan_parity.py',
    'tests/system/py/test_public_content_workflows.py',
    'tests/system/py/test_cylinder_size_fit.py',
    'tests/system/py/test_crystallite_shape_freedom.py',
    'tests/system/py/test_microstructure_switch.py',
}
# Checks beside their fixtures that the core job names one by one.
CORE_FIXTURE_FILES = {
    'tests/fixtures/magnetic_parent_settings/check_parent.py',
    'tests/fixtures/symmetry_mode_fitting/check_phase_profile_roundtrip.py',
}


def _file_selector(paths):
    exact = set(paths)
    prefixes = tuple(f'{path.rstrip("/")}/' for path in exact)
    return lambda path: path in exact or path.startswith(prefixes)


def _core_file_inventory():
    tracked = subprocess.check_output(
        ['git', '-C', str(ROOT), 'ls-files', '-z', '--', 'tests'],
        text=True,
        timeout=5,
    )
    tests = set()
    for path in tracked.split('\0'):
        name = path.rpartition('/')[2]
        if name.endswith('.py') and (name.startswith('test_') or name.endswith('_test.py')):
            tests.add(path)
    families = json.loads((ROOT / 'tests/test-groups.json').read_text(encoding='utf-8'))['groups']
    excluded = _file_selector([
        *families['app']['paths'],  # The app tier has its own prepared environment.
        *families['weekly-only']['paths'],  # The weekly CIF jobs collect this cohort.
        *ci_shard.table()['selector'],  # The instrumented selector job collects these.
    ])
    declared = {
        path
        for path in tests
        if path.startswith(('tests/unit/', 'tests/integration/'))
        or (path.count('/') == 1 and path.startswith('tests/test_'))
    } | CORE_SYSTEM_FILES
    assert all((ROOT / path).is_file() for path in CORE_FIXTURE_FILES), (
        'Each check the core job names beside its fixtures exists'
    )
    declared |= CORE_FIXTURE_FILES
    ordinary = {path for path in declared if not excluded(path)}
    # Fast pull requests leave the declared nightly-only files to the night job.
    nightly = _file_selector(families['nightly-only']['paths'])
    quick = {path for path in ordinary if not nightly(path)}
    return {'night': ordinary, 'pr': quick}


@pytest.fixture(scope='module')
def selection_inputs(tmp_path_factory):
    return _linux_selection_jobs(tmp_path_factory), _core_file_inventory(), _app_inventory()


def _task_command(step):
    task = shlex.split(step['run'])[-1]
    with (ROOT / 'pixi.toml').open('rb') as stream:
        config = tomllib.load(stream)
    tasks = config.get('tasks', {}) | config.get('feature', {}).get('app', {}).get('tasks', {})
    return tasks[task]['cmd']


CORE_ARGUMENT_RECORDER = r"""
mkdir() {
    if [[ $# == 2 && "$1" == -p && -d "$2" ]]; then return 0; fi
    command mkdir "$@"
}
tr() {
    if [[ $# != 2 || "$1" != -d || "$2" != '\r' ]]; then
        command tr "$@"
        return
    fi
    local line
    while IFS= read -r line; do printf '%s\n' "${line//$'\r'/}"; done
}
python() {
    case "$1" in
        -c|tools/ci/selector_files.py)
            # Run the real selector lookup once per argument list for this cadence.
            local key="$1:${3:-}"
            key="${key##*/}"
            if [[ ! -f "lookup-$key" ]]; then "$REAL_PYTHON" "$@" > "lookup-$key"; fi
            local -a lines
            mapfile -t lines < "lookup-$key"
            printf '%s\n' "${lines[@]}"
            ;;
        tools/ci/core_durations.py) record "$RECEIPT.durations" "$@" ;;
        *) echo "Unexpected selector command $1" >&2; return 2 ;;
    esac
}
record() { printf '%s\0' "$@"; printf '\n'; }
exec() { record "$RECEIPT" "$@"; exit; }
"""


def _recorded_arguments(stdout):
    recorded = {}
    for line in stdout.splitlines():
        if '\0' not in line:
            continue
        key, *argv = line.rstrip('\0').split('\0')
        assert key not in recorded, f'The selector must write a single receipt for {key}'
        recorded[key] = argv
    return recorded


def _core_calls(tmp_path, task, jobs, step):
    assert task[0] == 'bash', 'The core workflow must enter its shell selector task'
    script = tmp_path / task[1]
    script.parent.mkdir(parents=True)
    shutil.copyfile(ROOT / task[1], script)
    for name in (
        'tools/ci/selector_files.py',
        'tools/ci/ci-shards.json',
        'tests/test-groups.json',
    ):
        destination = tmp_path / name
        destination.parent.mkdir(exist_ok=True, parents=True)
        shutil.copyfile(ROOT / name, destination)
    # The shell needs actual paths for its glob, but the Python test bodies never run.
    for path in (ROOT / 'tests').glob('test_*.py'):
        (tmp_path / 'tests' / path.name).touch()
    run = '(source "$0")'
    commands = [
        CORE_ARGUMENT_RECORDER,
        f'export REAL_PYTHON={shlex.quote(Path(sys.executable).as_posix())}',
        'export RUNNER_OS=Linux EDI_CORE_GROUP=',
    ]
    for outer, context in jobs.items():
        env = _step_environment(step, context)
        name = outer.replace('/', '-')
        commands.extend((
            f'export RECEIPT={name} EDI_TEST_LIST=',
            'export ' + ' '.join(f'{key}={shlex.quote(val)}' for key, val in env.items()),
            run,
        ))
    commands.extend((
        'export RECEIPT=inventory EDI_TEST_LIST=1 EDI_TEST_SHARD=',
        run,
    ))
    result = subprocess.run(
        [environment_bash(), '-e', '-c', '\n'.join(commands), script.as_posix()],
        cwd=tmp_path,
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert result.returncode == 0, (
        f'The real core selector must produce arguments: {result.stderr}'
    )

    recorded = _recorded_arguments(result.stdout)
    assert recorded['inventory'][:3] == ['python', '-m', 'pytest'], (
        'The build must enter the pytest runner'
    )
    return recorded


def _core_shard_calls(jobs, recorded):
    inventory = recorded['inventory']
    assert inventory[3:5] == ['-p', 'tools.ci.outcomes'], (
        'The build and execution must use the outcomes plugin'
    )
    common = list(inventory)
    assert '--collect-only' in common, 'The build owns a collection-only core inventory'
    common.remove('--collect-only')
    calls = {}
    for outer in jobs:
        key = outer.replace('/', '-')
        if key in recorded:
            call, durations = recorded[key], recorded[f'{key}.durations']
            assert call[: len(common)] == common, (
                'Each part applies the build inventory arguments before splitting'
            )
            assert durations[2:] == common[5:], (
                'The timing writer sees the same inventory as the actual pytest invocation'
            )
            calls[outer] = call[len(common) :]
    return calls


def _core_groups(calls, core_count):
    sizes = Counter()
    selections = {}
    for outer, argv in calls.items():
        size = int(argv[argv.index('--splits') + 1])
        group = int(argv[argv.index('--group') + 1])
        algo = argv[argv.index('--splitting-algorithm') + 1]
        assert 1 <= group <= size and algo == 'least_duration', (
            'The actual runner requests a valid balanced group in the selected split'
        )
        sizes[size] += 1
        selections[outer] = group
    assert sizes == {core_count: core_count}, 'All core jobs use one common group count'
    return selections


PYTEST_FILE_COLLECTION = """
import json
import sys
from functools import cache
from pathlib import Path

import pytest


class FileItem(pytest.Item):
    def runtest(self):
        raise AssertionError('The file probe must only be collected')


class FileProbe(pytest.File):
    def collect(self):
        yield FileItem.from_parent(self, name='file')


class Inventory:
    def __init__(self):
        self.files = set()

    @pytest.hookimpl(wrapper=True)
    def pytest_collect_directory(self):
        directory = yield
        if directory is not None:
            # Explicit paths can revisit a directory with the same collection options.
            children = directory.collect
            directory.collect = cache(lambda: tuple(children()))
        return directory

    @pytest.hookimpl(tryfirst=True)
    def pytest_pycollect_makemodule(self, module_path, parent):
        return FileProbe.from_parent(parent, path=module_path)

    def pytest_collection_finish(self, session):
        root = Path.cwd()
        self.files = {item.path.relative_to(root).as_posix() for item in session.items}


inventories = {}
for cadence, arguments in json.load(sys.stdin).items():
    plugin = Inventory()
    status = pytest.main(
        ['--noconftest', '--confcutdir', str(Path.cwd()), '-p', 'no:cacheprovider', *arguments],
        plugins=[plugin],
    )
    if status not in (pytest.ExitCode.OK, pytest.ExitCode.NO_TESTS_COLLECTED):
        sys.exit(status)
    inventories[cadence] = sorted(plugin.files)
Path(sys.argv[1]).write_text(json.dumps(inventories), encoding='utf-8')
"""


def _pytest_file_inventory(root, arguments):
    # One probe per module leaves discovery and deselection to pytest without importing the suites.
    receipt = root / 'collected-files.json'
    result = subprocess.run(
        [sys.executable, '-c', PYTEST_FILE_COLLECTION, str(receipt)],
        cwd=ROOT,
        env=dict(
            os.environ,
            PYTEST_DISABLE_PLUGIN_AUTOLOAD='1',
            PYTEST_ADDOPTS='',
            PYTEST_PLUGINS='',
            EDI_TEST_LIST='',
            EDI_OUTCOMES='',
            EDI_NOT_PREPARED='',
        ),
        input=json.dumps(arguments),
        capture_output=True,
        text=True,
        timeout=30,
        check=False,
    )
    assert result.returncode == 0, (
        f'Pytest must collect the runner arguments: {result.stderr}\n{result.stdout[-3000:]}'
    )
    files = json.loads(receipt.read_text(encoding='utf-8'))
    return {cadence: set(paths) for cadence, paths in files.items()}


@pytest.fixture(scope='module')
def core_selection(tmp_path_factory, selection_inputs):
    (job, scenarios), _, _ = selection_inputs
    step = _first_step(job, lambda item: item.get('run', '').endswith(' core-tests'))
    assert step, 'The Linux workflow must invoke the original core task'
    task = _task_command(step)
    runs = {
        cadence: _core_calls(tmp_path_factory.mktemp(f'core_{cadence}'), task, parts, step)
        for cadence, parts in scenarios.items()
    }
    files = _pytest_file_inventory(
        tmp_path_factory.mktemp('core_files'),
        {cadence: recorded['inventory'][3:] for cadence, recorded in runs.items()},
    )
    return step, runs, files


def _assert_core_inventory(observed, expected, cadence):
    missing, extra = sorted(expected - observed), sorted(observed - expected)
    assert not missing and not extra, (
        f'The core runner must select the declared {cadence} inventory. '
        f'Missing files: {", ".join(missing) or "none"}. '
        f'Unexpected files: {", ".join(extra) or "none"}.'
    )


@pytest.mark.parametrize(
    ('cadence', 'total', 'before', 'core_count'),
    [('night', 110, 2, 83), ('pr', 6, 0, 5)],
    ids=['night', 'pr'],
)
def test_linux_core_plan_routes_every_test_to_one_outer_part(
    cadence, total, before, core_count, selection_inputs, core_selection
):
    (_, scenarios), core_inventory, _ = selection_inputs
    step, recorded_by_cadence, files_by_cadence = core_selection
    parts = scenarios[cadence]
    assert len(parts) == total, 'The actual Linux plan has its published job count'
    event = 'workflow_dispatch' if cadence == 'night' else 'pull_request'
    assert _active_parts(step, event, parts) == parts.keys(), (
        'Each healthy Linux job must reach the core selector entry point'
    )
    _assert_core_inventory(files_by_cadence[cadence], core_inventory[cadence], cadence)
    calls = _core_shard_calls(parts, recorded_by_cadence[cadence])
    assert list(calls) == list(parts)[before : before + core_count], (
        'The two setup-heavy night jobs and dedicated jobs run no core tests'
    )
    selections = _core_groups(calls, core_count)
    # All parts use the same file selectors, timings inputs and partition algorithm.
    # pytest-split assigns each collected test to exactly one of these groups.
    assert list(selections.values()) == list(range(1, core_count + 1)), (
        'Each outer Linux job must run its own ordered core group'
    )


def test_linux_night_app_plan_keeps_each_case_in_one_part(  # noqa: PLR0914
    selection_inputs, monkeypatch, tmp_path
):
    (job, scenarios), _, app_inventory = selection_inputs
    app = _first_step(job, lambda step: step.get('run', '').endswith(' group-app'))
    long = _first_step(job, lambda step: 'EDI_LONG_APP_NODE' in step.get('env', {}))
    qt = _first_step(job, lambda step: step.get('run', '').endswith(' app-test'))
    assert app and long and qt, 'The workflow declares all three app selection routes'
    task = _task_command(app)
    app_dirs = [arg for arg in task if arg.startswith('tests/')]
    assert app_dirs, 'The app task collects from its configured test directories'
    nodes, timings, setup = app_inventory
    inventory = [
        node
        for node in nodes
        if any(core_durations.covers(node.partition('::')[0], path) for path in app_dirs)
    ]
    long_nodes = set(
        json.loads((ROOT / 'tests/test-groups.json').read_text())['groups']['app-long']['nodes']
    )
    assert len(inventory) > 100 and long_nodes <= set(inventory), (
        'The banked app inventory includes its ordinary tests and the dedicated long cases'
    )
    monkeypatch.setattr(core_durations.runtime, 'load_manifest', lambda _bank: (0, timings))
    monkeypatch.setattr(core_durations.runtime, 'load_module_costs', lambda _bank: setup)
    monkeypatch.setattr(app_test_shard, 'app_weights', cache(app_test_shard.app_weights))
    monkeypatch.setattr(app_test_shard, 'part_starts', _memoize_app_starts())
    monkeypatch.setattr(app_test_shard, 'plan_files', _reuse_plan(app_test_shard.plan_files))
    pin_rows = ci_shard.table()['night_together']['Linux']
    pins = dict(
        zip(
            sorted(pin_rows, key=lambda path: (-pin_rows[path], path)),
            list(scenarios['night'])[: len(pin_rows)],
            strict=True,
        )
    )
    assert len(pins) == 2, 'The night reserves its first two jobs for setup-heavy files'
    for cadence, parts in scenarios.items():
        event = 'workflow_dispatch' if cadence == 'night' else 'pull_request'
        monkeypatch.setenv('CI_CADENCE', cadence)
        routed, dedicated = Counter(), Counter()
        qt_environments = []
        app_parts = _active_parts(app, event, parts)
        long_parts = _active_parts(long, event, parts)
        qt_parts = _active_parts(qt, event, parts)
        for outer, context in parts.items():
            if outer in app_parts:
                settings = _step_environment(app, context)
                assert '-p tools.ci.app_test_shard' in settings['PYTEST_ADDOPTS'], (
                    'The actual app step must load the collection selector'
                )
                for key in ('EDI_APP_TEST_SHARD', 'EDI_APP_TEST_PLATFORM', 'EDI_APP_GROUP'):
                    monkeypatch.setenv(key, settings[key])
                items = [SimpleNamespace(nodeid=node) for node in inventory]
                config = SimpleNamespace(hook=SimpleNamespace(pytest_deselected=lambda **_: None))
                app_test_shard.pytest_collection_modifyitems(config, items)
                assert all(
                    pins.get(item.nodeid.partition('::')[0], outer) == outer for item in items
                ), 'Each pinned app file stays whole in its designated night part'
                routed.update(item.nodeid for item in items)
            if outer in long_parts:
                assert shlex.split(long['run'])[-2:] == ['$EDI_LONG_APP_NODE', '-q'], (
                    'The dedicated app runner receives only the actual long test node'
                )
                dedicated[_step_environment(long, context)['EDI_LONG_APP_NODE']] += 1
            if outer in qt_parts:
                qt_environments.append(_step_environment(qt, context))
        if cadence == 'pr':
            assert not (routed or dedicated or qt_environments), (
                'The pull request schedules none of the nightly app selectors'
            )
            continue
        assert dedicated == Counter(long_nodes), 'Each long test gets exactly one dedicated job'
        assert routed + dedicated == Counter(inventory), (
            'The real app plugin and dedicated selectors assign each banked case exactly once'
        )
        _check_qt_routes(tmp_path, _task_command(qt), qt_environments, monkeypatch)


def _qt_entry_parts(root, task, environments):
    script = root / task[1]
    script.parent.mkdir(parents=True)
    shutil.copyfile(ROOT / task[1], script)
    files = root / 'tests/unit/app'
    files.mkdir(parents=True)
    for case in (ROOT / 'tests/unit/app').glob('tst_*.qml'):
        (files / case.name).touch()
    runner = Path(sys.executable).as_posix()
    assert task[0] == 'bash', 'The Qt task must enter its shell selector'
    commands = [
        CORE_ARGUMENT_RECORDER,
        r"""
dirname() {
    if [[ $# == 1 && "$1" == "$0" ]]; then
        printf '%s\n' "${1%/*}"
    else
        command dirname "$@"
    fi
}
""",
        # Sources of its own keep the selector from making the example collection first.
        'export EDI_ONLINE_SOURCES=unused',
        f'export EDI_OUTCOMES=unused EDI_APP_TEST_RUNNER={shlex.quote(runner)}',
    ]
    for index, env in enumerate(environments):
        commands.extend((
            f'export RECEIPT=qt-{index}',
            'export ' + ' '.join(f'{key}={shlex.quote(val)}' for key, val in env.items()),
            '(source "$0")',
        ))
    result = subprocess.run(
        [environment_bash(), '-e', '-c', '\n'.join(commands), script.as_posix()],
        cwd=root,
        capture_output=True,
        text=True,
        timeout=15,
        check=False,
    )
    assert result.returncode == 0, f'The Qt task must pass its actual selector: {result.stderr}'
    recorded = _recorded_arguments(result.stdout)
    parts = []
    for index in range(len(environments)):
        call = recorded[f'qt-{index}']
        assert call[:-1] == ['python3', 'tools/ci/qt_tier.py', runner, '--part'], (
            'The actual Qt launcher invokes only the requested part'
        )
        parts.append(call[-1])
    return parts


def _check_qt_routes(root, task, environments, monkeypatch):
    parts = _qt_entry_parts(root, task, environments)
    assert environments and {env['EDI_APP_GROUP'] for env in environments} == {''}, (
        'The ordinary Linux night selects the complete Qt file inventory'
    )
    monkeypatch.setenv('EDI_APP_GROUP', '')
    monkeypatch.setenv('EDI_OUTCOME_PLATFORM', 'Linux')
    files = qt_tier.cases()
    for reader in ('measured', 'measured_functions', 'before', 'limits', 'data_rows'):
        monkeypatch.setattr(qt_tier, reader, cache(getattr(qt_tier, reader)))
    measured = qt_tier.measured('Linux')
    functions = qt_tier.measured_functions('Linux')
    expected = qt_tier.pieces(files, measured, functions)
    for planner in ('split', 'function_cost', 'shares'):
        monkeypatch.setattr(qt_tier, planner, _reuse_plan(getattr(qt_tier, planner)))
    selected = defaultdict(list)
    for part in parts:
        for unit in qt_tier.part_units(files, 'Linux', part):
            selected[unit[0]].append(unit)
    assert Counter(unit for units in selected.values() for unit in units) == Counter(
        unit for unit, _ in expected
    ), 'The actual Qt part arguments select every committed file and split piece exactly once'
    for case, units in selected.items():
        if len(units) == 1:
            continue
        text = case.read_text(encoding='utf-8')
        suite = re.search(r'(?m)^\s*name\s*:\s*"([^"]+)"', text)
        functions = [
            function
            for function in re.findall(r'(?m)^\s*function\s+(test_\w+)\s*\(', text)
            if not function.endswith('_data')
        ]
        assert suite and functions, 'A split Qt file must expose its real suite and functions'
        tags = qt_tier.data_rows(case)
        assert tags.keys() <= set(functions), (
            'Every declared data row names an existing Qt function'
        )
        inventory = [
            f'{suite[1]}::{fn}{(":" + tag) if tag else ""}'
            for fn in functions
            for tag in tags.get(fn, [''])
        ]
        found = [function for unit in units for function in qt_tier.members(unit, inventory)]
        assert Counter(found) == Counter(inventory), (
            'Splitting a real Qt file schedules all its functions and explicit data rows once'
        )


PLAYED_BY_THE_SYSTEM_TIER = {
    'test_field_has_an_explicit_group_and_tab_predecessor',
    'test_field_pointer_aims_at_the_input_center',
    'test_status_strip_stays_fixed_and_drives_the_same_tutorial',
}


def test_only_the_checks_of_the_system_tier_have_no_row_in_the_app_tier():
    emptied = {
        (name, function)
        for name in ci_shard.table()['qt_data_rows']
        for function, tags in qt_tier.data_rows(Path(name)).items()
        if not tags
    }
    assert emptied == {
        ('tst_tutorial_navigation.qml', function) for function in PLAYED_BY_THE_SYSTEM_TIER
    }, 'An empty list of rows takes the whole check away, unless the system tests play its rows'


@pytest.mark.parametrize('name', sorted(ci_shard.table()['qt_data_rows']))
def test_an_emptied_list_of_rows_is_a_red_file(name, monkeypatch):
    rows = qt_tier.data_rows(Path(name))
    monkeypatch.setattr(
        qt_tier, 'functions', lambda *_: [f'Suite::{function}' for function in rows]
    )
    listed = qt_tier.selectors('unused', Path(name))
    assert len(listed) == sum(map(len, rows.values())), 'Each listed row is played once'
    for function, tags in rows.items():
        if not tags:
            continue
        emptied = {**rows, function: []}
        monkeypatch.setattr(qt_tier, 'data_rows', lambda _, emptied=emptied: emptied)
        with pytest.raises(qt_tier.NotLoadedError, match=function):
            qt_tier.selectors('unused', Path(name))


def _memoize_app_starts():
    original = app_test_shard.part_starts
    cached = cache(lambda platform, cadence: original(ci_shard.table(), platform, cadence))
    return lambda _table, platform, cadence: cached(platform, cadence)


def _reuse_plan(plan):
    """Reuse an unchanged partition while each selector still chooses its own part."""
    last_args = None
    last_result = None

    def select(*args):
        nonlocal last_args, last_result
        if args != last_args:
            last_result = plan(*args)
            last_args = args
        return last_result

    return select


def test_crysta_linux_python_fanout_follows_the_shared_table():
    counts = json.loads((ROOT / TABLE).read_text(encoding='utf-8'))
    assert all(
        counts['crysta_python_full']['Linux'][group] > 0 for group in ('nightly', 'others')
    ), 'The shared table still supplies both engine partitions to the public recipe'
    jobs = _workflow('ci.yml')
    assert all(
        'CRYSTA_PYTEST_SHARD' not in step.get('env', {})
        for job in jobs.values()
        for step in job.get('steps', ())
    ), 'The edi shard matrix cannot allocate an engine shard'


def test_crysta_shard_collection_balances_measured_nodes():
    # The engine's balancing plugin is no longer an edi collection input.
    assert not (ROOT / 'tools/ci/crysta_pytest.py').exists(), (
        'The consumer does not shadow the engine collection plugin'
    )
    jobs = _workflow('ci.yml')
    assert 'python-full' not in jobs and 'python-full-cache' not in jobs, (
        'edi does not select or run Python shards for the SDK it consumed'
    )


def test_edi_every_platform_has_its_own_report(tmp_path):
    stages = _platform_stages(_workflow('ci.yml'), tmp_path, _counts())
    for platform in PLATFORMS:
        reports = stages.get(platform, {}).get('report', [])
        assert len(reports) == 1, f'{platform} must have exactly one platform report'
        assert _first_step(reports[0][2], lambda step: REPORT in step.get('run', '')), (
            f'{platform} report must call the run-report tool'
        )


def _run_report(step, row, environment, jobs, summary, monkeypatch, *, test_parts):
    # Bash assembles the actual arguments, including the cadence-specific checks.
    command = 'python3() { printf "%s\\0" "$@"; }\n' + _render(step['run'], row)
    bindings = {
        '${{ needs.changes.outputs.mode }}': 'full',
        '${{ needs.changes.outputs.test_cadence }}': 'night',
        '${{ needs.changes.outputs.shards_linux }}': json.dumps(test_parts),
        '${{ needs.changes.outputs.macos_cadence }}': 'platform',
        '${{ needs.changes.outputs.shards_macos }}': json.dumps(test_parts),
        '${{ github.token }}': 'offline-report-fixture',
    }
    env = {key: bindings.get(value, value) for key, value in environment.items()}
    result = subprocess.run(
        [environment_bash(), '-eu', '-c', command],
        cwd=ROOT,
        env=os.environ | env,
        capture_output=True,
        timeout=5,
        check=False,
    )
    assert result.returncode == 0, f'The platform report command must execute: {result.stderr!r}'
    arguments = result.stdout.decode('utf-8').split('\0')[:-1]
    assert arguments[:1] == [REPORT], 'The workflow must run the real reporter'

    def api(request, timeout):
        assert '/runs/81/jobs?filter=all&' in request.full_url, (
            'The report requests every attempt so successful earlier shards remain visible'
        )
        assert timeout > 0, 'The report API request must be bounded'
        return io.BytesIO(json.dumps({'total_count': len(jobs), 'jobs': jobs}).encode())

    monkeypatch.setattr('urllib.request.urlopen', api)
    monkeypatch.setattr(sys, 'argv', arguments)
    monkeypatch.setenv('GITHUB_RUN_ID', '81')
    monkeypatch.setenv('GITHUB_RUN_ATTEMPT', '2')
    monkeypatch.setenv('GITHUB_REPOSITORY', 'enhantica/edi')
    monkeypatch.setenv('GITHUB_TOKEN', 'offline-report-fixture')
    monkeypatch.setenv('GITHUB_STEP_SUMMARY', str(summary))
    with pytest.raises(SystemExit) as result:
        runpy.run_path(str(ROOT / REPORT), run_name='__main__')
    return result.value.code


# The steps whose cases are divided between several parts, each with a share of its own.
SHARED_STEPS = {
    'Fast replay of the built-in App lessons',
    "Check the assistant's interface",
    'Check the slow shown Auto fit cases',
    'Check the shown Auto fit sequence cases',
    'Check the project-load cases of this Linux night part',
    "The app group's Python tests (tests/integration/app)",
}


@pytest.mark.parametrize(
    ('platform', 'cadence'), [('Linux', 'night'), ('macOS', 'platform'), ('Windows', 'night')]
)
def test_every_step_a_platform_report_asks_for_runs_on_one_of_its_parts(platform, cadence):
    jobs = _workflow('ci.yml')
    event = 'workflow_dispatch'
    route = ci_route(jobs, event, bindings={'inputs.release': True, 'inputs.core_only': False})
    route['bindings'] |= {
        'env.APP_PLATFORM': platform,
        'env.CI_CADENCE': cadence,
        'runner.os': platform,
        'steps.inputs.outputs.run': 'true',
    }
    ready = {
        (step, 'outcome'): 'success'
        for step in ('build', 'apphost', 'windows-build', 'onboarding', 'app-artifact')
    }
    count = ci_shard.count(ci_shard.table(), platform, cadence)
    parts = [f'{k}/{count}' for k in range(1, count + 1)]
    planned = []
    for part in parts:
        written = io.StringIO()
        with redirect_stdout(written):
            assert ci_shard.main(['steps', platform, part, cadence]) == 0, (
                f'The plan must name the steps of {platform} part {part}'
            )
        lines = [line for line in written.getvalue().splitlines() if '=' in line]
        planned.append({
            ('shard', key): value for key, _, value in (x.partition('=') for x in lines)
        })

    key = platform.lower()
    asked = {
        shlex.split(line)[shlex.split(line).index('--ran') + 1]
        for step in jobs[f'report-{key}']['steps']
        if '--ran' in step.get('run', '') and active(step, event, **route)
        for line in step['run'].splitlines()
        if '--ran' in line
    }
    assert len(asked) >= 5, f'The {platform} report must ask for its test steps by name'
    elsewhere = {
        step.get('name')
        for job in jobs.values()
        if job.get('name') in {f'build · {platform}', f'two threads · {platform}'}
        for step in job['steps']
    }
    times = {
        name: sum(
            any(
                step.get('name') == name and active(step, event, outputs=ready | part, **route)
                for step in jobs[f'test-{key}']['steps']
            )
            for part in planned
        )
        for name in asked - elsewhere
    }
    lost = {name for name, count in times.items() if not count}
    assert not lost, f'No {platform} part of a full run runs what its report asks for: {lost}'
    repeated = {name for name, count in times.items() if count > 1} - SHARED_STEPS
    assert not repeated, f'Several {platform} parts of a full run repeat one step: {repeated}'


@pytest.mark.parametrize(
    ('platform', 'cadence'), [('Linux', 'night'), ('macOS', 'push'), ('Linux', 'push')]
)
def test_the_report_expects_the_assistant_programs_their_step_starts(platform, cadence, tmp_path):
    step = next(
        step
        for step in _workflow('ci.yml')['test-linux']['steps']
        if step.get('name') == 'Check assistant edits, controls and runtime lifetime'
    )
    # Only the lists of programs are read: pixi and the command runner are stand-ins.
    (tmp_path / 'tools/ci').mkdir(parents=True)
    (tmp_path / 'tools/ci/run-each.sh').write_text('exit 0\n')
    started = subprocess.run(
        [environment_bash(), '-c', 'pixi() { echo "${@: -1}"; }\n' + step['run']],
        cwd=tmp_path,
        env={**os.environ, 'APP_PLATFORM': platform, 'CI_CADENCE': cadence},
        capture_output=True,
        text=True,
        check=False,
    )
    assert started.returncode == 0, f'The assistant step must list its programs: {started.stderr}'
    group = ci_shard.table()['qt_programs']['assistant']
    expected = group.get(platform, group.get(cadence, group['starts']))
    assert {Path(line).name for line in started.stdout.split()} == set(expected), (
        f'The report must expect of {platform} {cadence} only the programs that its step starts'
    )


def _groups():
    return json.loads((ROOT / 'tests/test-groups.json').read_text(encoding='utf-8'))['groups']


def test_a_qt_file_left_to_a_python_test_is_run_whole_by_it():
    cases = {path.relative_to(ROOT).as_posix() for path in qt_tier.cases()}
    for file, driver in _groups()['driven-by-a-test']['drivers'].items():
        assert file not in cases, f'{file} must not run alone as well, where it could only skip'
        source, text = (ROOT / file).read_text(), (ROOT / driver).read_text()
        assert Path(file).name in text, f'{driver} must run {file}'
        for name in re.findall(r'^\s*function (test_\w+)\(', source, re.MULTILINE):
            if name.endswith('_data'):
                continue
            # A driver names each function, whole or after the prefix it adds itself.
            short = name.removeprefix('test_')
            assert re.search(rf"['\"(:]{short}\b|\b{name}\b", text), (
                f'{driver} must run {name} of {file}'
            )


def test_what_no_job_can_run_is_named_with_its_reason_and_reported():
    lots = _groups()['outside-ci']['tests']
    names = [name for lot in lots for name in lot['names']]
    assert len(names) == len(set(names)), 'A test that no job runs is named once'
    for lot in lots:
        assert len(lot['reason'].split()) > 8, 'Each lot says in a sentence why no job can run it'
    for name in names:
        path, _, node = name.partition('::')
        assert (ROOT / path).exists(), f'{name} must still exist, or leave the group'
        assert not node or f'def {node.partition("[")[0]}(' in (ROOT / path).read_text(), (
            f'{name} must still be a test, or leave the group'
        )
    shown = subprocess.run(
        [sys.executable, str(ROOT / 'tools/ci/selector_files.py'), 'outside'],
        capture_output=True,
        text=True,
        check=False,
    )
    assert shown.returncode == 0, f'The system parts must get the group: {shown.stderr}'
    assert {line.partition('=')[2] for line in shown.stdout.splitlines()} == set(names), (
        'The system parts and their list must leave out exactly the group'
    )
    assert 'selector_files.py outside' in (ROOT / 'tools/ci/system-tests-part.sh').read_text(), (
        'The one script that lists and runs the system tier must leave the group out'
    )
    report = '\n'.join(run_report.outside_list())
    missing = [one for one in [*names, *(lot['reason'] for lot in lots)] if one not in report]
    assert not missing, f'The report of a full run must name each of them: {missing}'


def _require_report_route(jobs, platform, report, checks):
    deps = _needs(report)
    assert any(jobs[key].get('name') == f'build · {platform}' for key in deps), (
        f'{platform} report must wait for its build'
    )
    assert {key for key, _, _, _ in checks} <= deps, (
        f'{platform} report must wait for every test shard and static check'
    )
    assert not report.get('continue-on-error'), f'{platform} report must retain failures'
    if platform == 'WebAssembly':
        fast = ci_route(jobs, 'push', ref='refs/heads/dev')
        states = dict.fromkeys(deps - {'changes'}, 'skipped')
        assert not active(report, 'push', states=states, **fast), (
            'An unselected WebAssembly platform does not publish an empty report'
        )
    event = 'workflow_dispatch'
    route = ci_route(jobs, event)
    for key in deps - {'changes'}:
        for conclusion in ('success', 'failure', 'skipped', 'cancelled'):
            states = dict.fromkeys(deps, 'success')
            states[key] = conclusion
            assert active(report, event, states=states, **route), (
                f'{platform} report must run when a check concludes {conclusion}'
            )
    step = _first_step(
        report, lambda item: REPORT in item.get('run', '') and '--ran' not in item['run']
    )
    assert step and not step.get('continue-on-error'), (
        f'{platform} must retain failure from its aggregate report'
    )
    prior = report['steps'][: report['steps'].index(step)]
    states = {'earlier-report-step': 'failure'} if any(item.get('run') for item in prior) else {}
    assert active(step, 'push', states=states), (
        f'{platform} must report once checked out, including after an earlier check fails'
    )
    return step


@pytest.mark.parametrize('platform', PLATFORMS)
def test_edi_reports_receive_every_shard_and_static_failure(platform, tmp_path, monkeypatch):
    jobs = _workflow('ci.yml')
    roles = _platform_stages(jobs, tmp_path, _counts())[platform]
    reports = roles.get('report', [])
    assert reports, f'{platform} must have a failure-reporting job'
    _, _, report, row = reports[0]
    checks = [*roles.get('tests', []), *roles.get('static', [])]
    assert roles.get('tests'), f'{platform} must report results from its test shards'
    step = _require_report_route(jobs, platform, report, checks)
    names = [name for _, name, _, _ in checks]
    api_jobs = [
        {
            'name': name,
            'conclusion': 'failure',
            'run_attempt': 2 if index % 2 else 1,
            'steps': [{'name': f'diagnostic {index}', 'conclusion': 'failure'}],
        }
        for index, name in enumerate(names)
    ]
    foreign = 'test · other-platform · 1/1'
    api_jobs.append({'name': foreign, 'conclusion': 'failure', 'steps': []})
    api_jobs.extend(
        {'name': name, 'run_attempt': 3, 'conclusion': 'success', 'steps': []} for name in names
    )
    summary = tmp_path / f'{platform}.md'
    test_parts = [part['shard'] for _, _, _, part in roles['tests'] if 'shard' in part]
    if platform == 'macOS':
        assert step['env']['MACOS_CADENCE'] == '${{ needs.changes.outputs.macos_cadence }}', (
            'The Mac report uses the Mac test cadence selected by the changes job'
        )
        assert step['env']['MACOS_TEST_SHARDS'] == '${{ needs.changes.outputs.shards_macos }}', (
            'The Mac report receives the Mac matrix output from the changes job'
        )
    report_status = _run_report(
        step,
        row,
        report.get('env', {}) | step.get('env', {}),
        api_jobs,
        summary,
        monkeypatch,
        test_parts=test_parts,
    )
    assert report_status == 1, f'{platform} report must fail when its test or static checks fail'
    contents = summary.read_text(encoding='utf-8')
    assert foreign not in contents, f'{platform} report must stay within its own platform'
    for index, name in enumerate(names):
        assert re.search(rf'{re.escape(name)}[^\n]*diagnostic {index}(?!\d)', contents), (
            f'{platform} report must name {name} and its failed step together'
        )
