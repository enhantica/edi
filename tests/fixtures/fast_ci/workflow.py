"""Exercise critical PR workflow paths with offline process/action transports."""

import copy
import fnmatch
import hashlib
import os
import re
import shlex
import shutil
import subprocess
import sys
from pathlib import Path

from tests.fixtures.e09_t75_workflow import active
from tools.ci.source_lists import mark_entry


def matrix_cases(job):
    matrix = job.get('strategy', {}).get('matrix', {})
    return matrix.get('include', [{}])


def resolve(value, matrix):
    value = str(value)
    for key, item in matrix.items():
        value = re.sub(r'\$\{\{\s*matrix\.' + re.escape(key) + r'\s*\}\}', str(item), value)
    return value


SYSTEM_EVENTS = ('schedule', 'workflow_dispatch')
APP_CACHE_PATHS = (
    'build/app/app/edi_app',
    'build/app/app/edi_app_tests',
    'build/app/app/edi_assistant_guard',
)
OBSERVER_CACHE_PATHS = ('build/tutorial-transactions',)
CACHE_PATHS = {'edi-app': APP_CACHE_PATHS, 'edi-observer': OBSERVER_CACHE_PATHS}
ROOT = Path(__file__).resolve().parents[3]


def reachable(node, jobs, matrix, event='push', *, advisory=False):
    node = copy.deepcopy(node)
    if 'if' in node:
        condition = str(node['if']) if not isinstance(node['if'], bool) else node['if']
        if isinstance(condition, str):
            for key, item in matrix.items():
                condition = condition.replace('matrix.' + key, repr(item))
        node['if'] = condition
    assert active(
        node,
        event,
        states=dict.fromkeys(jobs, 'success'),
        outputs={('inputs', 'run'): 'true', ('observer', 'outcome'): 'success'},
        bindings={
            'runner.os': matrix.get('platform'),
            'inputs.release': event == 'workflow_dispatch',
            'needs.changes.outputs.full': 'true',
        },
    ), f'The required workflow artifact or time-gate path must execute on {event}'
    continuation = node.get('continue-on-error', False)
    if isinstance(continuation, str):
        continuation = active({'if': continuation}, event, states=dict.fromkeys(jobs, 'success'))
    assert bool(continuation) is advisory, (
        'The workflow continuation matches the required artifact or advisory timing contract'
    )


def needs(job):
    value = job.get('needs', [])
    return {value} if isinstance(value, str) else set(value)


def dependencies(jobs, name, visited=frozenset()):
    if name in visited:
        return set()
    direct = needs(jobs[name])
    assert direct <= jobs.keys(), 'Critical workflow dependencies must name actual jobs'
    return direct | {
        ancestor for child in direct for ancestor in dependencies(jobs, child, visited | {name})
    }


def require_events(workflow, events_required):
    events = workflow.get('on', workflow.get(True, {}))
    assert set(events_required) <= set(events), 'Required workflow events retain their triggers'


def run_boundary(command, root, kind, code, shell='bash'):
    root.mkdir(parents=True, exist_ok=True)
    binary = root / 'bin'
    binary.mkdir(exist_ok=True)
    marker = root / 'executed'
    marker.unlink(missing_ok=True)
    gate = root / 'tools/ci/system_shard_time.py'
    gate.parent.mkdir(parents=True, exist_ok=True)
    gate.write_text(
        'import os, pathlib, sys\n'
        'pathlib.Path(os.environ["BOUNDARY_MARKER"]).write_text("timing")\n'
        'sys.exit(int(os.environ["BOUNDARY_EXIT"]))\n'
    )
    pixi = binary / 'pixi'
    pixi.write_text(
        '#!' + sys.executable + '\nimport os, pathlib, sys\n'
        'if sys.argv[1:3] == ["run", "python"]:\n'
        '    os.execv(sys.executable, [sys.executable, *sys.argv[3:]])\n'
        'assert "app-build" in sys.argv, "unsupported workflow task transport"\n'
        'pathlib.Path(os.environ["BOUNDARY_MARKER"]).write_text("app")\n'
        'sys.exit(int(os.environ["BOUNDARY_EXIT"]))\n'
    )
    pixi.chmod(0o755)
    env = {
        **os.environ,
        'PATH': str(binary) + ':' + os.environ['PATH'],
        'BOUNDARY_MARKER': str(marker),
        'BOUNDARY_EXIT': str(code),
        'RUNNER_TEMP': str(root),
    }
    script = root / 'step.sh'
    script.write_text(command)
    result = run_shell(shell, script, root, env, timeout=2)
    assert marker.is_file() and marker.read_text() == kind, (
        'The real workflow command must execute its required process, not echo or comment it'
    )
    assert (result.returncode == 0) == (code == 0), (
        'The critical workflow command must propagate the actual process verdict'
    )


def run_shell(shell, script, root, environment, *, timeout):
    shell = 'bash -e {0}' if shell is None else shell
    shell = 'bash --noprofile --norc -e -o pipefail {0}' if shell == 'bash' else shell
    assert '{0}' in shell, 'A critical workflow shell must have an executable script boundary'
    if 'tools/ci/public_log.py' in shlex.split(shell):
        tools = root / 'tools/ci'
        tools.mkdir(parents=True, exist_ok=True)
        for filename in ('public_log.py', 'source_lists.py'):
            shutil.copyfile(ROOT / 'tools/ci' / filename, tools / filename)
        private_line = b'synthetic private engine line'
        lines = root / 'source-lines'
        marks = root / 'source-marks'
        lines.write_text(hashlib.sha256(private_line).hexdigest() + '\n', encoding='ascii')
        marks.write_text(mark_entry(private_line) + '\n', encoding='ascii')
        environment = {
            **environment,
            'CRYSTA_SOURCE_LINE_LIST': str(lines),
            'CRYSTA_SOURCE_MARK_LIST': str(marks),
        }
    return subprocess.run(
        [str(script) if word == '{0}' else word for word in shlex.split(shell)],
        cwd=root,
        env=environment,
        capture_output=True,
        text=True,
        timeout=timeout,
        check=False,
    )


def cache_family(step):
    key = step.get('with', {}).get('key', '')
    return next((family for family in CACHE_PATHS if key.startswith(family + '-')), None)


def cache_payload(options, family):
    path = options.get('path')
    assert isinstance(path, str) and tuple(sorted(path.splitlines())) == CACHE_PATHS[family], (
        f'The {family} cache transfers exactly its declared app or observer payload'
    )


def cache_save(step):
    uses = step.get('uses', '')
    return 'cache/save' in uses or (uses == './.github/actions/store' and cache_family(step))


def requires_observer(app):
    return any('tutorial-transactions' in step.get('run', '') for step in app['steps'])


def workflow_shell(workflow, job, step):
    default = workflow.get('defaults', {}).get('run', {}).get('shell')
    default = job.get('defaults', {}).get('run', {}).get('shell', default)
    return step.get('shell', default)


def artifact_routes(workflow, root):
    require_events(workflow, ('pull_request', 'push', *SYSTEM_EVENTS))
    for event in SYSTEM_EVENTS:
        _artifact_routes(workflow, root / event, event)


def app_uploads(workflow, root, event):  # noqa: PLR0914 - declared workflow and cache bindings
    jobs = workflow['jobs']
    producers = {
        name: job
        for name, job in jobs.items()
        if job.get('name') != 'app · Windows'
        and any('app-build' in s.get('run', '') for s in job.get('steps', []))
    }
    assert producers, 'System shards require a normal-app artifact producer'
    uploads = {}
    for name, job in producers.items():
        static_platform = job.get('env', {}).get('APP_PLATFORM')
        placements = [{'platform': static_platform}] if static_platform else matrix_cases(job)
        for matrix in placements:
            reachable(job, jobs, matrix, event)
            build_steps = [s for s in job['steps'] if 'app-build' in s.get('run', '')]
            build_step = build_steps[0]
            reachable(build_step, jobs, matrix, event)
            for code in (0, 1):
                run_boundary(
                    resolve(build_step['run'], matrix),
                    root / name,
                    'app',
                    code,
                    workflow_shell(workflow, job, build_step),
                )
            artifacts = [
                step
                for step in job['steps']
                if (
                    cache_save(step)
                    and (
                        cache_family(step)
                        or 'edi_app' in str(step.get('with', {}).get('path', ''))
                    )
                )
                or (
                    'upload-artifact' in step.get('uses', '')
                    and 'edi_app' in str(step.get('with', {}).get('path', ''))
                )
            ]
            assert artifacts, 'The normal app must be uploaded beyond screenshot outputs'
            families = set()
            for step in artifacts:
                reachable(step, jobs, matrix, event)
                options = step['with']
                cached = bool(cache_save(step))
                if cached:
                    family = cache_family(step)
                    assert family, 'Every app cache belongs to a declared workflow handoff'
                    cache_payload(options, family)
                    binding = 'env.APP_PLATFORM' if static_platform else 'matrix.platform'
                    expected = family + '-${{ ' + binding + ' }}-${{ github.run_id }}'
                    assert options.get('key') == expected, (
                        'The app handoff must bind the platform and this exact workflow run'
                    )
                    families.add(family)
                identity = options['key' if cached else 'name']
                if static_platform:
                    identity = identity.replace('${{ env.APP_PLATFORM }}', static_platform)
                resource = cached, resolve(identity, matrix)
                assert resource not in uploads, 'An app resource has only one workflow producer'
                uploads[resource] = name
            if requires_observer(job):
                assert families == set(CACHE_PATHS), (
                    'The normal app and the tutorial observer must have separate publishers'
                )
    return uploads


def _artifact_routes(workflow, root, event):
    jobs = workflow['jobs']
    uploads = app_uploads(workflow, root, event)
    consumers = {
        name: job
        for name, job in jobs.items()
        if any('system-tests' in s.get('run', '') for s in job.get('steps', []))
    }
    assert consumers, 'The artifact gate must observe every actual system consumer'
    for name, job in consumers.items():
        for matrix in matrix_cases(job):
            reachable(job, jobs, matrix, event)
            downloads = [
                s
                for s in job['steps']
                if 'download-artifact' in s.get('uses', '')
                or ('cache/restore' in s.get('uses', '') and cache_family(s))
            ]
            matched = set()
            for step in downloads:
                cached = 'cache/restore' in step.get('uses', '')
                options = step.get('with', {})
                family = cache_family(step)
                if cached:
                    assert (
                        options.get('key')
                        == family + '-${{ matrix.platform }}-${{ github.run_id }}'
                    ), 'The restored app handoff binds the platform and this exact workflow run'
                    assert not options.get('restore-keys') and (
                        options.get('fail-on-cache-miss', False) is (family == 'edi-app')
                    ), 'The app is required and the observer may be absent, with no fallback'
                    cache_payload(options, family)
                pattern = resolve(
                    options.get('key' if cached else 'name', options.get('pattern', '')), matrix
                )
                compatible = [
                    producer
                    for (producer_cached, artifact), producer in uploads.items()
                    if producer_cached == cached and fnmatch.fnmatch(artifact, pattern)
                ]
                if compatible:
                    reachable(step, jobs, matrix, event)
                    assert len(compatible) == 1 and compatible[0] in dependencies(jobs, name), (
                        'Each system consumer must wait for its unique platform artifact producer'
                    )
                    matched.add(family or 'artifact')
            assert matched & {'edi-app', 'artifact'}, (
                'Every system matrix case must restore the producer app artifact'
            )
            if any(
                requires_observer(jobs[producer])
                for producer in uploads.values()
                if producer in dependencies(jobs, name)
            ):
                assert 'edi-observer' in matched, (
                    'System shards restore the optional observer for this platform and run'
                )
            for step in job['steps']:
                if 'system-tests' in step.get('run', ''):
                    reachable(step, jobs, matrix, event)
                assert 'app-build' not in step.get('run', ''), (
                    'System consumers must not compile a second app'
                )


def timing_route(workflow, root, *, advisory=False):
    require_events(workflow, ('schedule',))
    jobs = workflow['jobs']
    systems = {
        name
        for name, job in jobs.items()
        if any('system-tests' in s.get('run', '') for s in job.get('steps', []))
    }
    found = False
    for name, job in jobs.items():
        steps = [
            s for s in job.get('steps', []) if 'tools/ci/system_shard_time.py' in s.get('run', '')
        ]
        if not steps:
            continue
        assert systems and systems <= dependencies(jobs, name), (
            'The nightly comparator must depend on every completed system job'
        )
        reachable(job, jobs, {}, event='schedule', advisory=advisory)
        for step in steps:
            reachable(step, jobs, {}, event='schedule')
            for code in (0, 1, 2):
                run_boundary(
                    step['run'], root / name, 'timing', code, workflow_shell(workflow, job, step)
                )
        found = True
    assert found, 'The nightly workflow must invoke and enforce the same tested shard comparator'
    for slow in (False, True):
        timing_evidence(workflow, root / ('slow' if slow else 'green'), slow=slow)


def timing_evidence(workflow, root, *, slow=False, mutation=None):  # noqa: PLR0912, PLR0914, PLR0915
    """Run the workflow's actual nightly collector and replay against independent REST pages."""
    import collections  # noqa: PLC0415
    import json  # noqa: PLC0415

    import yaml  # noqa: PLC0415

    from tests.integration.py.test_nightly_and_branch_artifacts import (  # noqa: PLC0415
        nightly_history,
        page,
    )

    root.mkdir(parents=True, exist_ok=True)
    job = workflow['jobs']['system-time']
    system = workflow['jobs']['system']
    legs = system['strategy']['matrix']
    if 'part' in legs:
        platform = system['env']['APP_PLATFORM']
        matrix = [{'platform': platform, 'part': part} for part in legs['part']]
    else:
        matrix = legs['include']
    # The macOS shards belong to the macOS full run (ADR-0147). GitHub lists their job once in a
    # nightly, skipped and under its unexpanded name, as runs 51223484843 and 51284541607 show.
    elsewhere = workflow['jobs'].get('system-macos')
    if elsewhere:
        assert "needs.changes.outputs.macos_only == 'true'" in elsewhere['if'], (
            'A nightly leaves the macOS system shards to the macOS full run'
        )
    inventory = collections.Counter(row['platform'] for row in matrix)
    dev = 'inputs.scheduled' in str(job.get('if', ''))
    history = nightly_history(dev=dev)
    history['shards'] = {sha: dict(inventory) for sha in history['shards']}
    if slow is None:
        history['list'] = [page('workflow_runs', [history['runs']['31']])]
    for rid in history['runs']:
        template = history['jobs'][rid][0]['jobs'][0]
        jobs = [
            {
                **template,
                'id': template['id'] * 10 + index,
                'name': f'system · {row["platform"]} · {row["part"]}/{inventory[row["platform"]]}',
            }
            for index, row in enumerate(matrix)
        ]
        if elsewhere:
            jobs.append({
                **template,
                'id': template['id'] * 10 + len(matrix),
                'name': elsewhere['name'],
                'conclusion': 'skipped',
            })
        if rid == '31' and slow:
            jobs[0]['completed_at'] = '2026-11-24T02:13:00Z'
        history['jobs'][rid] = [page('jobs', jobs)]
    if mutation == 'stale-id':
        history['runs']['31']['id'] = 32
    if mutation == 'wrong-head':
        history['runs']['31']['head_sha'] = 'd' * 40
        history['jobs']['31'][0]['jobs'] = [
            {**row, 'head_sha': 'd' * 40} for row in history['jobs']['31'][0]['jobs']
        ]
    if mutation == 'partial-history':
        history['list'][0]['total_count'] += 1
    if mutation == 'moving-candidate':
        history['runs']['30']['created_at'] = '2026-11-21T01:00:00Z'
    (root / 'api.json').write_text(json.dumps(history))
    (root / 'workflow.yml').write_text(yaml.safe_dump(workflow))
    (root / 'system-time').mkdir()
    scripts = {
        'gh': r"""import json, os, sys
from pathlib import Path
from urllib.parse import parse_qs, urlsplit
address = urlsplit(sys.argv[-1].split('/actions/', 1)[1])
history = json.loads(Path(os.environ['EVIDENCE_ROOT'], 'api.json').read_text())
page = int(parse_qs(address.query).get('page', ['1'])[0]) - 1
parts = address.path.split('/')
if parts[0] == 'workflows':
    assert address.path == 'workflows/ci.yml/runs', 'The collector requires the primary workflow'
    item = history['list'][page]
elif parts[-1] == 'jobs':
    attempt = str(history['runs'][parts[1]]['run_attempt'])
    assert parts == ['runs', parts[1], 'attempts', attempt, 'jobs'], (
        'The read chooses the exact attempt'
    )
    item = history['jobs'][parts[1]][page]
else:
    item = history['runs'][parts[1]]
print(json.dumps(item))
""",
        'git': """import os,sys
from pathlib import Path
if sys.argv[1]=='show': print(Path(os.environ['EVIDENCE_ROOT'], 'workflow.yml').read_text())
elif sys.argv[1]!='fetch': sys.exit(2)
""",
        'pixi': """import os,sys
assert sys.argv[1:3] == ['run','python'], 'Only the real timing command is transported'
os.execv(sys.executable,[sys.executable,*sys.argv[3:]])
""",
    }
    binary = root / 'bin'
    binary.mkdir(exist_ok=True)
    for name, content in scripts.items():
        path = binary / name
        path.write_text('#!' + sys.executable + '\n' + content)
        path.chmod(0o755)
    producer = Path(__file__).resolve().parents[3] / 'tools/ci/system_shard_time.py'
    gate = root / 'tools/ci/system_shard_time.py'
    gate.parent.mkdir(parents=True, exist_ok=True)
    gate.symlink_to(producer)
    env = {
        **os.environ,
        'PATH': str(binary) + os.pathsep + os.environ['PATH'],
        'RUNNER_TEMP': str(root),
        'EVIDENCE_ROOT': str(root),
        'GITHUB_REPOSITORY': 'example/edi',
        'GITHUB_RUN_ID': '31',
        'GITHUB_SHA': 'a' * 40,
    }
    steps = [
        step for step in job['steps'] if 'tools/ci/system_shard_time.py' in step.get('run', '')
    ]
    assert len(steps) == 2, 'Nightly collection and replay have distinct workflow steps'
    completed = []
    for step in steps:
        reachable(step, workflow['jobs'], {}, event='schedule')
        command = step['run'].replace('${{ github.sha }}', 'a' * 40)
        if '--fetch-only' in command:
            if mutation == 'current-is-main':
                command = command.replace('$GITHUB_RUN_ID', '30')
            if mutation == 'swap':
                command = command.replace('history.json', 'swapped.json')
        script = root / f'step-{len(completed)}.sh'
        script.write_text(command)
        result = run_shell(workflow_shell(workflow, job, step), script, root, env, timeout=3)
        completed.append(result)
        if result.returncode:
            break
    receipt = root / 'system-time/history.json'
    record = root / 'system-time/record.json'
    if mutation == 'swap':
        assert [result.returncode for result in completed] == [0, 2], (
            'A different receipt path is written successfully and the comparator refuses it'
        )
        assert (root / 'system-time/swapped.json').is_file() and not receipt.exists(), (
            'The collector completed and wrote only the deliberately swapped receipt'
        )
        assert 'cannot read the history' in completed[1].stdout and not record.exists(), (
            'A missing selected receipt cannot become a no-baseline verdict'
        )
        return
    if mutation:
        reason = {
            'current-is-main': 'not this run 30 at the pull request head',
            'stale-id': 'run 31 was read as run 32',
            'wrong-head': 'not this run 31 at the pull request head',
            'partial-history': 'lists 4 workflow_runs, 3 were read',
            'moving-candidate': "reads differently from its listing: ['created_at']",
        }[mutation]
        assert len(completed) == 1 and completed[0].returncode == 2, (
            'An unproved API read fails closed in the collector before comparison'
        )
        assert reason in completed[0].stdout, (
            f'The workflow reaches the {mutation} refusal: {completed[0].stdout}'
        )
        assert not receipt.exists() and not record.exists(), (
            'A refused history produces neither replay evidence nor a no-baseline verdict'
        )
        return
    assert receipt.is_file(), 'The nightly comparator must receive the actual history.json'
    actual = json.loads(receipt.read_text())
    assert actual['runs']['31']['head_sha'] == 'a' * 40, (
        'Live collection records the exact current nightly'
    )
    expected = 1 if slow else 0
    assert len(completed) == 2 and completed[1].returncode == expected, (
        'The nightly replay enforces the original comparison evidence after live collection'
    )
    if slow is None:
        assert record.is_file() and set(actual['runs']) == {'31'}, (
            'A whole history with no earlier run produces a no-baseline receipt'
        )
        verdict = json.loads(record.read_text())
        assert (verdict['baseline'], verdict['run'], verdict['head_sha']) == (
            None,
            31,
            'a' * 40,
        ), 'The durable no-baseline receipt names the current nightly and exact head'
    else:
        assert '30' in actual['runs'] and 'baseline is run 30' in completed[1].stdout, (
            'The workflow compares the most recent earlier baseline by absolute timestamp'
        )
        assert not record.exists(), 'An admitted earlier run never emits a no-baseline verdict'
