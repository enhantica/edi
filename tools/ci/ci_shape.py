# SPDX-License-Identifier: BSD-3-Clause
"""Check that each platform of tools/ci/ci-shards.json has one job shape in ci.yml (ADR-0121).

    python3 tools/ci/ci_shape.py [WORKFLOW]
    python3 BASE/tools/ci/ci_shape.py --required BASE/tools/ci/required-steps.json

The second form checks the workflows in the current directory against another commit's list of
required jobs and steps. CI's lint job runs the base branch's copy of this file and of the list, so
a pull request cannot drop a job, a step or the check itself together with its entry (ADR-0147).

Each platform P has `build · P`, `test · P · <shard>` over the shards the `changes` job gives it,
`static · P · <shard>` beside the build, and `report · P` after all of them. Each desktop platform
also has `native · P` beside its build, whose archive the build restores. The run-wide `Report`
job needs every one of these jobs.
No test part may be planned to end within LATE_MARGIN minutes of the minute its tests stop.
Prints each problem and exits 1.
"""

from __future__ import annotations

import json
import math
import re
import sys
import tomllib
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
TABLE = ROOT / 'tools/ci/ci-shards.json'
WORKFLOWS = ROOT / '.github/workflows'
DURATIONS = ROOT / 'tools/ci/job-durations.json'
HOSTED_RUNNERS = {'ubuntu-24.04', 'ubuntu-22.04', 'macos-15', 'windows-2022', 'windows-2025'}
PUBLICATION_ENVIRONMENTS = {
    'dev-webapp.yml': {'deploy': 'github-pages'},
    'installers.yml': {'publish-installers': 'testing-feed'},
    'pages.yml': {'publish-docs': 'public-site', 'publish-wasm': 'public-site'},
    'release-publish.yml': {'publish-webapp': 'public-site', 'publish-downloads': 'public-site'},
}

# The only environments a job that reads crysta's source may use (ADR-0148).
SOURCE_ENVIRONMENTS = {'crysta-source', 'codesign', 'public-site', 'testing-feed'}


def needs(job: dict) -> set[str]:
    value = job.get('needs') or []
    return {value} if isinstance(value, str) else set(value)


def handoff(spec: dict, platform: str) -> list[str]:
    """The test job takes the producer's artifact and never invokes the app build."""
    steps = spec.get('steps') or []
    browser = platform == 'WebAssembly'
    forbidden = 'wasm-build' if browser else 'app-build'
    verify = {
        'WebAssembly': 'Verify the browser package and extract the published site',
        'Windows': 'Verify the restored Windows app executable set',
    }.get(platform, 'Verify the restored app executable set')
    found = []
    if any(re.search(rf'(?<![\w-]){forbidden}(?![\w-])', step.get('run', '')) for step in steps):
        found.append(f'{platform}: a test shard runs {forbidden} instead of the build artifact')
    if not any(step.get('name') == verify and step.get('run') for step in steps):
        found.append(f'{platform}: a test shard does not verify its build artifact')
    app_group = 'pixi run --skip-deps group-app'
    if platform in {'Linux', 'macOS'} and not any(
        step.get('run') == app_group
        and '-p tools.ci.app_test_shard' in step.get('env', {}).get('PYTEST_ADDOPTS', '')
        and step['env'].get('EDI_APP_TEST_SHARD') == '${{ matrix.shard }}'
        and step['env'].get('EDI_APP_TEST_PLATFORM') == '${{ env.APP_PLATFORM }}'
        for step in steps
    ):
        found.append(
            f'{platform}: the test shard must run an app group slice on the retained build'
        )
    return found


def system_app_handoff(jobs: dict) -> list[str]:
    """System shards read retained outputs from the successful producer in their own run."""
    path = 'build/edi-app-artifact'
    attempt = '${{ steps.app-artifact.outputs.attempt }}'
    handoff = {
        'name': 'edi-app-test-${{ env.APP_PLATFORM }}-${{ env.APP_ATTEMPT }}',
        'path': path,
    }
    found = []
    for key, platform in (('system', 'linux'), ('builders', 'linux'), ('cif', 'linux')):
        job = jobs.get(key) or {}
        build = f'build-{platform}'
        producer = jobs.get(build) or {}
        artifact = 'edi-app-test-${{ env.APP_PLATFORM }}-' + attempt
        uploads = [
            step['with']
            for step in producer.get('steps', [])
            if step.get('uses') == './.github/actions/store'
            and step.get('with', {}).get('artifact') == artifact
        ]
        upload = uploads[0] if len(uploads) == 1 else {}
        days = upload.get('retention-days')
        env = job.get('env') or {}
        bound = {
            'APP_ATTEMPT': f'${{{{ needs.{build}.outputs.app_attempt }}}}',
        }
        if (
            build not in needs(job)
            or producer.get('outputs', {}).get('app_attempt') != attempt
            or bound.items() - env.items()
            or str(env.get('APP_PLATFORM')).lower() not in {'${{ matrix.platform }}', platform}
        ):
            found.append(f'{key}: bind the app to the platform producer attempt')
        if (
            upload.get('path') != path
            or upload.get('if-no-files-found') != 'error'
            or type(days) is not int
            or days < 1
        ):
            found.append(f'{key}: retain the app artifact for queued system tests')
        steps = job.get('steps') or []
        gates = [
            step
            for step in steps
            if step.get('id') in {'app-artifact', 'apphost'}
            or step.get('name') == 'Tests (declared group, system part)'
        ]
        if (
            [step.get('id') for step in gates] != ['app-artifact', 'apphost', None]
            or gates[0].get('uses') != 'actions/download-artifact@v4'
            or gates[0].get('with') != handoff
            or 'app_test_artifact.py restore --attempt "$APP_ATTEMPT"'
            not in gates[1].get('run', '')
            or any(step.get('if') or step.get('continue-on-error') for step in gates[:2])
        ):
            found.append(
                f'{key}: download and verify the same-run app artifact before system tests'
            )
        if any(
            'actions/cache' in step.get('uses', '')
            and step.get('with', {}).get('key', '').startswith(('edi-app-', 'edi-observer-'))
            for step in steps
        ):
            found.append(f'{key}: do not cache the app or observer handoff')
    return found


def sdk_build(spec: dict, key: str) -> list[str]:
    """Native builds only start once the run holds crysta's archives."""
    success = "&& needs.crysta-sdk.result == 'success' &&"
    if 'crysta-sdk' not in needs(spec) or success not in spec.get('if', ''):
        return [f'{key} must require a successful crysta-sdk']
    return []


def native_handoff(spec: dict, platform: str) -> list[str]:
    """The build job takes the native job's archive and compiles no native tree of its own."""
    steps = spec.get('steps') or []
    if any('EDI_CORE_TARGETS' in (step.get('env') or {}) for step in steps) or not any(
        step.get('uses') == 'actions/download-artifact@v4'
        and str((step.get('with') or {}).get('name', '')).startswith('edi-native-')
        for step in steps
    ):
        return [f"{platform}: the build job must restore the native job's archive, not compile it"]
    return []


# What compiles or tests crysta, by the text that starts it.
CRYSTA_PRODUCERS = re.compile(
    r'workflows/crysta(?:-sdk)?\.yml|crysta-compile(?!\.sh"? --key)|crysta-browser-observers'
    r'|crysta_tasks\.py|pack-sdk\.sh|web_(?:parallel|simd)/build\.py'
)
CRYSTA_WORKFLOWS = {'crysta-pin.yml', 'crysta-sdk.yml', 'crysta.yml', 'isodistort.yml'}


def crysta_path_problems(workflows: dict[str, dict]) -> list[str]:
    """Only crysta-pin.yml reaches what builds or tests crysta (ADR-0147)."""
    found = []
    for script in sorted((ROOT / 'tools/ci').glob('*.sh')):
        lines = script.read_text(encoding='utf-8').splitlines()
        code = '\n'.join(line for line in lines if not line.lstrip().startswith(('#', 'echo ')))
        if not script.name.startswith('crysta-') and (match := CRYSTA_PRODUCERS.search(code)):
            found.append(f'{script.name}: {match[0]} builds or tests crysta')
    for filename, workflow in sorted(workflows.items()):
        called = {'uses': [], 'run': []}
        for job in (workflow.get('jobs') or {}).values():
            for node in [job, *(job.get('steps') or [])]:
                for key in called:
                    called[key] += str(node.get(key) or '').splitlines()
        code = [line for line in called['run'] if not line.lstrip().startswith('#')]
        text = '\n'.join([*called['uses'], *code])
        if filename not in CRYSTA_WORKFLOWS and (match := CRYSTA_PRODUCERS.search(text)):
            found.append(f'{filename}: {match[0]} builds or tests crysta; only crysta-pin.yml may')
        if filename != 'crysta-pin.yml':
            found += [
                f'{filename}: only crysta-pin.yml may call {name}'
                for name in sorted(CRYSTA_WORKFLOWS - {'crysta-pin.yml'})
                if f'workflows/{name}' in text and filename in CRYSTA_WORKFLOWS
            ]
        jobs = workflow.get('jobs') or {}
        for key, job in jobs.items():
            takes = any('actions/crysta-sdk' in s.get('uses', '') for s in job.get('steps') or [])
            if filename in CRYSTA_WORKFLOWS or not takes:
                continue
            if 'crysta-archives.yml' not in jobs.get('crysta-sdk', {}).get('uses', ''):
                found.append(f'{filename}: {key} takes a crysta archive the run never fetched')
            elif 'crysta-sdk' not in before(jobs, key):
                found.append(f'{filename}: {key} must start after crysta-sdk')
    return found


def sparse_holds(patterns: list[str], path: str) -> bool:
    """Whether a non-cone sparse checkout holds `path`: the last pattern over it wins."""
    held = False
    parts = path.split('/')
    for raw in patterns:
        pattern = raw.strip()
        if not pattern or pattern.startswith('#'):
            continue
        keep = not pattern.startswith('!')
        pattern = pattern.lstrip('!')
        folder = pattern.endswith('/')
        anchored = '/' in pattern.strip('/')
        body = re.escape(pattern.strip('/')).replace(r'\*', '[^/]*')
        for depth in range(1, len(parts) + 1):
            if folder and depth == len(parts):
                break
            candidate = '/'.join(parts[:depth])
            if re.fullmatch(
                body, candidate if (anchored or pattern.startswith('/')) else parts[depth - 1]
            ):
                held = keep
                break
    return held


def checkout_holds(job: dict, path: str) -> bool:
    """Whether the job's own checkout holds `path`, as actions/checkout reads its sparse inputs."""
    for step in job.get('steps') or []:
        if not str(step.get('uses', '')).startswith('actions/checkout@') or (
            step.get('with') or {}
        ).get('path'):
            continue
        given = (step.get('with') or {}).get('sparse-checkout')
        if not given:
            return True
        patterns = str(given).splitlines()
        if str((step.get('with') or {}).get('sparse-checkout-cone-mode', True)).lower() != 'false':
            return '/' not in path or any(
                path.startswith(p.strip().strip('/') + '/') for p in patterns if p.strip()
            )
        return sparse_holds(patterns, path)
    return False


def recipe_input_problems(workflows: dict[str, dict]) -> list[str]:
    """A job that computes the archive recipe checks out every file the recipe reads."""
    from crysta_archives import INPUTS  # noqa: PLC0415

    found = []
    for filename, workflow in sorted(workflows.items()):
        for key, job in (workflow.get('jobs') or {}).items():
            text = '\n'.join(str(s.get('run') or '') for s in job.get('steps') or [])
            if 'crysta_archives.py' not in text and 'crysta_pin.py' not in text:
                continue
            found += [
                f'{filename}: {key} computes the archive recipe without {name} in its checkout'
                for name in INPUTS
                if not checkout_holds(job, name)
            ]
    return found


def before(jobs: dict, key: str) -> set[str]:
    """Every job that has ended before this one starts."""
    found: set[str] = set()
    waiting = list(needs(jobs[key]))
    while waiting:
        name = waiting.pop()
        if name not in found:
            found.add(name)
            waiting += needs(jobs.get(name, {}))
    return found


def desktop_reuse(spec: dict, platform: str) -> list[str]:
    """Keep fetch, verification and the fresh build decision on the same path."""
    build = 'windows-build' if platform == 'Windows' else 'apphost'
    order = ['previous-app', 'previous-app-fetch', 'previous-app-verify', build]
    relevant = [step for step in spec.get('steps', []) if step.get('id') in order]
    if [step['id'] for step in relevant] != order:
        return [f'{platform}: find, fetch and verify the earlier app before choosing its build']
    select, download, check, producer = relevant
    gate = "${{ !cancelled() && steps.previous-app.outputs.run-id != '' }}"
    verify_gate = "${{ !cancelled() && steps.previous-app-fetch.outcome == 'success' }}"
    reuse = "${{ steps.previous-app-verify.outcome == 'success' }}"
    loader = 'windows_app_artifact.py' if platform == 'Windows' else 'app_test_artifact.py restore'
    inputs = download.get('with') or {}
    found = []
    if (
        'find_native_artifact.py --app ' not in select.get('run', '')
        or download.get('if') != gate
        or download.get('uses') != 'actions/download-artifact@v4'
        or inputs.get('run-id') != '${{ steps.previous-app.outputs.run-id }}'
        or inputs.get('name') != '${{ steps.previous-app.outputs.artifact }}'
    ):
        found.append(f'{platform}: fetch the exact run and artifact selected by the app finder')
    expected = {
        'APP_RUN': '${{ steps.previous-app.outputs.run-id }}',
        'APP_ATTEMPT': '${{ steps.previous-app.outputs.attempt }}',
    }
    if (
        check.get('if') != verify_gate
        or loader not in check.get('run', '')
        or expected.items() - check.get('env', {}).items()
        or inputs.get('path') != 'build/earlier-app'
        or '--run "$APP_RUN" --attempt "$APP_ATTEMPT"' not in check.get('run', '')
    ):
        found.append(f'{platform}: verify the downloaded app against the recorded attempt')
    if (
        not all(step.get('continue-on-error') is True for step in relevant[:3])
        or (producer.get('env') or {}).get('REUSED') != reuse
        or 'if [ "$REUSED" = true ]; then' not in producer.get('run', '')
    ):
        found.append(
            f'{platform}: reuse only the verified attempt and keep the fresh build fallback'
        )
    return found


def moc_handoff(jobs: dict, static: str, build: str) -> list[str]:
    def runs(key: str, command: str) -> int:
        steps = (jobs.get(key) or {}).get('steps') or []
        return sum(command in step.get('run', '') for step in steps)

    spec = jobs.get(static) or {}
    named = f'${{{{ needs.{build}.outputs.moc_artifact }}}}'
    if (
        needs(spec) != {'changes', build}
        or (spec.get('env') or {}).get('MOC_ARTIFACT') != named
        or runs(static, 'moc_artifact.py restore') != 1
        or runs(build, 'moc_artifact.py pack') != 1
    ):
        return [f'{static} must verify the generated moc files {build} packed']
    return []


def report_needs(jobs: dict, platform_jobs: list[str]) -> list[str]:
    missing = set(platform_jobs) - needs(jobs.get('report') or {})
    return [f'Report does not need {key}' for key in sorted(missing)]


def publication_problems(filename: str, workflow: dict) -> list[str]:
    """Keep the testing feed and public site publishers in their reviewed environments."""
    jobs = workflow.get('jobs') or {}
    expected = PUBLICATION_ENVIRONMENTS.get(filename, {})
    found = []
    for key, environment in expected.items():
        if jobs.get(key, {}).get('environment') != environment:
            found.append(f'{filename}: {key} must use the {environment} environment')
    for key in sorted(jobs.keys() - expected.keys()):
        assigned = jobs[key].get('environment')
        name = assigned.get('name') if isinstance(assigned, dict) else assigned
        if isinstance(name, str) and name.lower() == 'testing-feed':
            found.append(f'{filename}: {key} cannot use the testing-feed environment')
    return found


def source_key_problems(filename: str, workflow: dict) -> list[str]:
    """Every job that reads crysta's source names only environments that may."""
    found = []
    for key, job in (workflow.get('jobs') or {}).items():
        text = json.dumps(job)
        if 'CRYSTA_READ_KEY' not in text and './.github/actions/crysta-source' not in text:
            continue
        assigned = job.get('environment')
        name = assigned.get('name') if isinstance(assigned, dict) else assigned
        named = set(re.findall(r"'([^']+)'", name)) if '${{' in str(name) else {name}
        if not named or not named <= SOURCE_ENVIRONMENTS:
            found.append(f'{filename}: {key} reads the source in {name!r}, which may not')
    return found


def conjuncts(condition: str) -> list[str]:
    """The top-level && terms of a workflow condition; one top-level || makes it a single term."""
    terms, depth, start, quoted = [], 0, 0, False
    text = ' '.join(condition.split())
    for i, char in enumerate(text):
        quoted ^= char == "'"
        depth += 0 if quoted else (char == '(') - (char == ')')
        if not quoted and depth == 0 and text.startswith('||', i):
            return [text]
        if not quoted and depth == 0 and text.startswith('&&', i):
            terms.append(text[start:i].strip())
            start = i + 2
    return [*terms, text[start:].strip()]


def preview_problems(filename: str, workflow: dict) -> list[str]:
    """The draft reservation, the preview's first release write, waits for the credentials."""
    if filename != 'installers.yml':
        return []
    job = (workflow.get('jobs') or {}).get('preview-version') or {}
    condition = str(job.get('if') or '')
    # Without one of these functions GitHub runs a job only after every job it needs succeeded.
    waits = not re.search(r'\b(always|cancelled|failure|success)\s*\(', condition)
    proven = waits or "needs.credentials.result == 'success'" in conjuncts(condition)
    if 'credentials' not in needs(job) or not proven:
        return [f'{filename}: preview-version must wait for a successful credentials job']
    return []


def app_replay_problems(jobs: dict) -> list[str]:
    """Keep the exact-head desktop replay separate from the build graph."""
    replay = jobs.get('replay-app') or {}
    if replay.get('name') != 'replay · ${{ matrix.platform }}':
        return ['the desktop replay must have a separate job name from the ordinary test shards']
    matrix = replay.get('strategy', {}).get('matrix', {}).get('include', [])
    if {item.get('platform') for item in matrix} != {'Linux', 'macOS', 'Windows'}:
        return ['the app replay must cover all three desktop platforms']
    if needs(replay) != {'changes'} or replay.get('env', {}).get('CRYSTA_SOURCE_SHA') != (
        '${{ needs.changes.outputs.crysta_sha }}'
    ):
        return ['the app replay must use the shared Crysta pin']
    found = []
    changes = jobs.get('changes') or {}
    if (
        changes.get('if')
        or changes.get('outputs', {}).get('mode') != '${{ steps.cadence.outputs.mode }}'
        or "needs.changes.outputs.mode == 'replay'" not in replay.get('if', '')
    ):
        found.append('an app replay must resolve the shared pin and skip ordinary builds')
    steps = replay.get('steps') or []
    downloads = [
        step.get('with') or {} for step in steps if 'download-artifact' in step.get('uses', '')
    ]
    required = {
        ('build/earlier-app', '${{ steps.producer.outputs.artifact }}'),
        ('crysta-sdk-archives', 'edi-crysta-sdk-${{ env.APP_SDK }}'),
    }
    if {(item.get('path'), item.get('name')) for item in downloads} != required or any(
        item.get('run-id') != '${{ steps.producer.outputs.run-id }}' for item in downloads
    ):
        found.append('the desktop replay must fetch both archives from the selected producer run')
    commands = '\n'.join(step.get('run', '') for step in steps)
    if (
        'workflow_dispatch' not in replay.get('if', '')
        or '--from-run "$REPLAY_SOURCE"' not in commands
        or 'app_test_artifact.py restore' not in commands
        or 'windows_app_artifact.py' not in commands
        or re.search(r'\b(?:core-build|app-build|app-windows-build\.py)\b', commands)
    ):
        found.append('the desktop replay must verify the selected artifact without building')
    return found


def written_rows(text: str, workflow: dict) -> list | None:
    """The rows of every choice in `inputs.x && '[...]' || '[...]'`, None for any other text.

    Only an input the workflow declares may choose, and each choice needs rows of its own.
    """
    quoted = r"'(\[[^']*\])'"
    choice = rf'inputs\.([\w-]+)\s*&&\s*{quoted}\s*\|\|\s*'
    if not re.fullmatch(rf'(?:{choice})*{quoted}', text.strip()):
        return None
    triggers = workflow.get('on', workflow.get(True))
    declared = {
        name
        for trigger in (triggers.values() if isinstance(triggers, dict) else [])
        for name in (trigger or {}).get('inputs') or {}
        if isinstance(trigger, dict)
    }
    if not {match[1] for match in re.finditer(choice, text)} <= declared:
        return None
    try:
        choices = [json.loads(match[1]) for match in re.finditer(quoted, text)]
    except ValueError:
        return None
    return [row for rows in choices for row in rows] if all(choices) else None


def matrix_runners(workflow: dict, job: dict, key: str) -> list:
    """The value of `key` in each matrix row, [] when the rows cannot be read as data."""
    matrix = (job.get('strategy') or {}).get('matrix') or {}
    if not isinstance(matrix, dict):
        return []
    axis, rows = matrix.get(key, []), matrix.get('include', [])
    if isinstance(rows, str):
        text = re.fullmatch(r'\$\{\{\s*fromJSON\((.*)\)\s*}}', rows.strip())
        text = text[1] if text else ''
        output = re.fullmatch(r'needs\.([\w-]+)\.outputs\.([\w-]+)', text)
        if output:
            # Another job may hold the rows, written out in its output.
            producer = workflow['jobs'].get(output[1], {}) if output[1] in needs(job) else {}
            value = str((producer.get('outputs') or {}).get(output[2]))
            text = value.strip().removeprefix('${{').removesuffix('}}')
        rows = written_rows(text, workflow)
    if not isinstance(axis, list) or not isinstance(rows, list):
        return []
    named = [
        row.get(key) if isinstance(row, dict) else None
        for row in rows
        if not (axis and isinstance(row, dict) and key not in row and joins(row, matrix))
    ]
    return axis + named


def joins(row: dict, matrix: dict) -> bool:
    """Whether GitHub adds this row to combinations of the axes instead of running it by itself."""
    axes = {name: values for name, values in matrix.items() if name != 'include'}
    # `exclude` may have removed the combination the row would join.
    return 'exclude' not in axes and all(
        isinstance(values, list) and (name not in row or row[name] in values)
        for name, values in axes.items()
    )


def runner_problems(filename: str, workflow: dict) -> list[str]:
    """Every job runs on a GitHub-hosted image named in the workflow itself."""
    found = []
    for key, job in (workflow.get('jobs') or {}).items():
        # An input of a called workflow may choose its runners.
        found += [
            f'{filename}: {key} must not pass a repository variable as {name}'
            for name, value in (job.get('with') or {}).items()
            if re.search(r'\bvars\b', str(value))
        ]
        if 'runs-on' not in job:
            continue
        runner = job['runs-on']
        labels = runner if isinstance(runner, list) and len(runner) == 1 else [runner]
        axis = re.fullmatch(r'\$\{\{\s*matrix\.([\w-]+)\s*}}', str(labels[0]))
        if axis:
            labels = matrix_runners(workflow, job, axis[1])
        if not labels or not all(
            isinstance(label, str) and label in HOSTED_RUNNERS for label in labels
        ):
            found.append(
                f'{filename}: {key} must run on a GitHub-hosted runner named in the workflow, '
                f'not {runner!r}'
            )
    return found


def job_cap(key: str, table: dict) -> int | None:
    """The longest limit a job may have, None for a job without an entry."""
    if key in table['waits']:
        return table['waits'][key]['limit']
    # The first measurement replaces the provisional limit, also while its entry is still there.
    if key in table['measured']:
        # GitHub counts whole minutes; starting a runner and restoring a cache take a few of them.
        return max(5, math.ceil(1.5 * table['measured'][key]['minutes']))
    return table['unmeasured'].get(key, {}).get('limit')


# The Linux tests' limit: the longer one is for the night's parts, the assistant's among them.
NIGHT_LIMIT = re.compile(
    r"\$\{\{ needs\.changes\.outputs\.test_cadence == 'night' && (\d+) \|\| (\d+) }}"
)


def runner_timeouts(filename: str, workflow: dict) -> list[str]:
    """Every runner job's timeout is at most 1.5 times its longest measured successful duration."""
    table = json.loads(DURATIONS.read_text(encoding='utf-8'))
    found = []
    for key, job in workflow.get('jobs', {}).items():
        if 'runs-on' not in job:
            continue
        timeout = job.get('timeout-minutes')
        limits = {f'{filename}/{key}': timeout}
        if (filename, key) == ('crysta-sdk.yml', 'build') and isinstance(timeout, str):
            # The SDK build chooses a constant by platform; the final default is Linux.
            matrix = r"\$\{\{ (?:matrix\.platform == '[a-z0-9-]+' && \d+ \|\| )+\d+ }}"
            if re.fullmatch(matrix, timeout):
                arms = re.findall(r"== '([a-z0-9-]+)' && (\d+)", timeout)
                arms.append(('linux-64', re.findall(r'\d+', timeout)[-1]))
                limits = {f'{filename}/{key} · {name}': int(limit) for name, limit in arms}
        if (filename, key) == ('ci.yml', 'test-linux') and (
            match := NIGHT_LIMIT.fullmatch(str(timeout))
        ):
            limits = {
                f'{filename}/{key} · night': int(match[1]),
                f'{filename}/{key}': int(match[2]),
            }
        for name, limit in limits.items():
            if type(limit) is not int or not 0 < limit < 360:
                found.append(
                    f'{filename}: {key} needs an explicit timeout below the hosted runner limit'
                )
            elif (cap := job_cap(name, table)) is None:
                found.append(f'{name} has no measured duration in {DURATIONS.name}')
            elif limit > cap:
                found.append(
                    f'{name} may run {limit} minutes, over the {cap} allowed by {DURATIONS.name}'
                )
    return found


def problems(workflow: dict, table: dict) -> list[str]:  # noqa: PLR0915
    """Every way ci.yml departs from the shape the table asks for."""
    jobs = workflow.get('jobs') or {}
    outputs = (jobs.get('changes') or {}).get('outputs') or {}
    found = []
    # The code is analysed once, on Linux (ADR-0147); the browser keeps its startup check.
    if not {'Linux', 'WebAssembly'} <= set(table.get('static', [])) <= set(table['shards']):
        found.append('Linux and WebAssembly need static parts, and only listed platforms have any')

    def bounded(key: str) -> None:
        timeout = jobs.get(key, {}).get('timeout-minutes')
        if key == 'test-linux' and (match := NIGHT_LIMIT.fullmatch(str(timeout))):
            timeout = max(int(match[1]), int(match[2]))
        if not isinstance(timeout, int) or isinstance(timeout, bool) or not 0 < timeout < 360:
            found.append(f'{key} needs an explicit timeout below the hosted runner limit')

    def job(key: str, name: str, after: set[str], shard: str | None = None) -> None:
        if key not in jobs:
            found.append(f'no job {key} ({name})')
            return
        spec = jobs[key]
        title = name if shard is None else f'{name} · ${{{{ matrix.shard }}}}'
        if spec.get('name') != title:
            found.append(f'{key} is named {spec.get("name")!r}, not {title!r}')
        if not after <= needs(spec):
            found.append(f'{key} does not need {", ".join(sorted(after - needs(spec)))}')
        if shard is not None:
            matrix = (spec.get('strategy') or {}).get('matrix') or {}
            want = f'${{{{ fromJSON(needs.changes.outputs.{shard}) }}}}'
            if matrix.get('shard') != want:
                found.append(f'{key} does not take its shards from {shard}')

    platform_jobs = []
    for platform in table['shards']:
        p = platform.lower()
        shards = f'shards_{p}'
        if shards not in outputs:
            found.append(f'the changes job has no output {shards}')
        build, test, static, report = (
            f'{role}-{p}' for role in ('build', 'test', 'static', 'report')
        )
        job(build, f'build · {platform}', {'changes'})
        if p in {'linux', 'macos', 'windows'} and build in jobs:
            found += sdk_build(jobs[build], build)
            found += desktop_reuse(jobs[build], platform)
            found += native_handoff(jobs[build], platform)
        native = [f'native-{p}'] if p in {'linux', 'macos', 'windows'} else []
        for key in native:
            job(key, f'native · {platform}', {'changes'})
            if key in jobs:
                found += sdk_build(jobs[key], key)
        job(test, f'test · {platform}', {build}, shards)
        bounded(test)
        if test in jobs:
            found += handoff(jobs[test], platform)
        keys = [build, test, static]
        static_shards = shards
        if platform in table.get('static_shards', {}):
            static_shards = f'static_shards_{p}'
            if static_shards not in outputs:
                found.append(f'the changes job has no output {static_shards}')
        job(static, f'static · {platform}', {'changes'}, static_shards)
        bounded(static)
        if p != 'webassembly':
            found += moc_handoff(jobs, static, build)
        job(report, f'report · {platform}', {*keys, *native})
        platform_jobs += [*native, *keys, report]
    found += report_needs(jobs, [*platform_jobs, 'replay-app', 'qualify-app-linux'])
    found += app_replay_problems(jobs)
    found += system_app_handoff(jobs)
    for key in ('system', 'builders', 'cif'):
        bounded(key)
    web_static = jobs.get('static-webassembly', {}).get('steps', [])
    if not any('tools/ci/wasm_static.py' in step.get('run', '') for step in web_static):
        found.append('WebAssembly static checks must run the browser startup syntax check')
    return found


# The cadences of each platform's tests in the full runs. A pull request is not checked: it runs
# none of the app's steps, which its plan still counts.
CADENCES = {
    'Linux': ('night',),
    'macOS': ('platform', 'push'),
    'Windows': ('night',),
    'WebAssembly': ('night',),
}
# Minutes a part's planned end stays before its stop: in the full run of 1 January 2027 a part's
# tests ended up to 2.7 minutes after the set-up in ci-shards.json and their own times.
LATE_MARGIN = 3


def late_parts(workflow: dict, table: dict) -> list[str]:
    """Every test part whose planned end is too near the minute its tests stop."""
    # Only here: ci.yml runs the base's copy of this file alone with --required, without these two.
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import ci_shard  # noqa: PLC0415
    import outcomes  # noqa: PLC0415

    found = []
    for platform in table['shards']:
        job = workflow['jobs'].get(f'test-{platform.lower()}', {})
        minutes = (job.get('env') or {}).get('JOB_MINUTES')
        if type(minutes) is not int:
            found.append(f'test-{platform.lower()} gives no JOB_MINUTES to stop its tests by')
            continue
        for cadence in CADENCES[platform]:
            ends = ci_shard.ends(table, platform, cadence)
            shards = ci_shard.plan(table, platform, cadence)
            for k, (shard, end) in enumerate(zip(shards, ends, strict=True), 1):
                # A part with one pytest case alone may end it in the minutes of grace.
                stop = minutes - outcomes.RESERVE
                stop += outcomes.GRACE if shard.get('long_app_node') else 0
                if end / 60 > stop - LATE_MARGIN:
                    runs = ', '.join(ci_shard.test_units(shard)) or 'core'
                    found.append(
                        f'{platform} {cadence} part {k}/{len(shards)} ({runs}) is planned to end '
                        f'after {end / 60:.1f} minutes; its tests stop after {stop}, and it needs '
                        f'{LATE_MARGIN} before that: split it (tools/ci/ci-shards.json)'
                    )
    return found


PART = re.compile(r' · (?:\S+ )?(\d+)/(\d+)$')
PLACEHOLDER = re.compile(r'\$\{\{(.*?)\}\}')


def plain(condition: object) -> str:
    """A condition's text without its wrapper or line breaks, '' for none."""
    if condition is None:
        return ''
    text = str(condition).lower() if isinstance(condition, bool) else str(condition)
    return ' '.join(text.strip().removeprefix('${{').removesuffix('}}').split())


def condition(node: dict) -> str:
    """What decides whether a job or step runs and whether its failure counts."""
    soft = node.get('continue-on-error')
    return plain(node.get('if')) + (f' [continue-on-error: {plain(soft)}]' if soft else '')


def matrix_rows(job: dict) -> list[dict]:
    """The matrix rows written in the workflow, [] when a step of the run computes them."""
    matrix = (job.get('strategy') or {}).get('matrix') or {}
    if isinstance(matrix, str):
        return []
    include = matrix.get('include')
    if isinstance(include, list):
        return include
    if isinstance(include, str):
        # fromJSON(condition && '[...]' || '[...]') names the rows of every route.
        rows = [row for text in re.findall(r"'(\[.*?\])'", include) for row in json.loads(text)]
        return [row for i, row in enumerate(rows) if row not in rows[:i]]
    axes = [
        (key, values)
        for key, values in matrix.items()
        if key != 'exclude' and isinstance(values, list)
    ]
    return [{key: value} for key, values in axes for value in values] if len(axes) == 1 else []


def job_names(job: dict, key: str) -> list[str]:
    """The names GitHub shows, each cut before the first value only the run knows."""

    def name(row: dict) -> str:
        title = str(job.get('name') or key)
        for match in PLACEHOLDER.finditer(title):
            value = row.get(match[1].strip().removeprefix('matrix.'))
            if value is None:
                return title[: title.index(match[0])].rstrip(' ·') or key
            title = title.replace(match[0], str(value), 1)
        return title

    return [name(row) for row in matrix_rows(job) or [{}]]


def workflow_jobs(workflows: dict[str, dict], filename: str, prefix: str = '', above=()) -> list:
    """Every job of a workflow as (name, conditions, steps), through the workflows it calls."""
    found = []
    for key, job in (workflows.get(filename, {}).get('jobs') or {}).items():
        conditions = [*above, condition(job)]
        called = job.get('uses', '')
        if called.startswith('./.github/workflows/'):
            name = f'{prefix}{job.get("name") or key} / '
            found += workflow_jobs(workflows, called.rsplit('/', 1)[1], name, conditions)
            continue
        steps: dict[str, list[str]] = {}
        for step in job.get('steps') or []:
            if step.get('name'):
                steps.setdefault(step['name'], []).append(condition(step))
        conditions = [text for text in conditions if text]
        found += [(prefix + name, conditions, steps) for name in job_names(job, key)]
    return found


def rows(required: dict) -> set[tuple]:
    """The jobs and steps a first pull request declared as going away."""
    retired = required.get('retired', [])
    return {(row['workflow'], row['job'], row.get('step')) for row in retired}


def required_problems(required: dict, workflows: dict[str, dict]) -> list[str]:
    """Every listed job and step that is gone, renamed, badly split or newly conditional."""
    retired = rows(required)
    found = []
    for filename, jobs in required['workflows'].items():
        present = workflow_jobs(workflows, filename)
        for title, entry in jobs.items():
            if (filename, title, None) in retired:
                continue
            mine = [job for job in present if PART.sub('', job[0]) == title]
            parts = [part for name, _, _ in mine if (part := PART.search(name))]
            numbers = sorted((int(part[1]), int(part[2])) for part in parts)
            if numbers and numbers != [(k, len(mine)) for k in range(1, len(mine) + 1)]:
                found.append(f'{filename}: {title!r} is not split into parts 1 to N of one N')
            if not parts and len(mine) < entry.get('runs', 1):
                found.append(f'{filename}: {len(mine)} jobs {title!r}, not {entry.get("runs", 1)}')
            for name, conditions, steps in mine:
                if conditions not in entry['if']:
                    found.append(f'{filename}: {name!r} has another condition: {conditions}')
                for step, accepted in entry['steps'].items():
                    if (filename, title, step) in retired:
                        continue
                    if step not in steps:
                        found.append(f'{filename}: {name!r} has no step {step!r}')
                    elif not set(steps[step]) <= set(accepted.get('if', [''])):
                        what = f'{step!r} of {name!r}'
                        found.append(f'{filename}: {what} has another condition: {steps[step]}')
    return found


def route_problems(base: dict, own: dict) -> list[str]:
    """Each base route keeps its workflow, its jobs stay required and its selected jobs stay on it.

    A job leaves a route, or a required job becomes a selected one, only after a base-branch
    `retired` row names that route and job, as a removal of a job or step does.
    """
    gone = {(row['route'], row['job']) for row in base.get('retired', []) if row.get('route')}
    found = []
    for route, spec in base['routes'].items():
        mine = own['routes'].get(route)
        if mine is None:
            if (route, None) not in gone:
                found.append(
                    f'required-steps.json: route {route} has no retired row on the base branch'
                )
            continue
        if mine['workflow'] != spec['workflow']:
            found.append(f'required-steps.json: route {route} moved to {mine["workflow"]}')
        on = {*mine['jobs'], *mine.get('selected', [])}
        found += [
            f'required-steps.json: route {route} no longer requires {title!r}'
            for title in spec['jobs']
            if title not in mine['jobs'] and (route, title) not in gone
        ]
        found += [
            f'required-steps.json: route {route} no longer names {title!r}'
            for title in spec.get('selected', [])
            if title not in on and (route, title) not in gone
        ]
    return found


def contract_problems(base: dict, own: dict, workflows: dict[str, dict]) -> list[str]:
    """The base branch's list holds for these workflows, and the change keeps its own list usable.

    A removal takes two pull requests: the first adds a `retired` row, the second removes the job
    or step. A new condition goes the same way, as a second accepted text.
    """
    retired = rows(base)
    found = required_problems(base, workflows)
    for filename, jobs in base['workflows'].items():
        kept = own['workflows'].get(filename, {})
        for title, entry in jobs.items():
            steps = kept.get(title, {}).get('steps', {})
            lost = [step for step in entry['steps'] if step not in steps]
            for step in [None] if title not in kept else lost:
                if {(filename, title, None), (filename, title, step)} & retired:
                    continue
                what = f'{title!r}' if step is None else f'{step!r} of {title!r}'
                found.append(f'required-steps.json: {what} has no retired row on the base branch')
    # A list that does not fit its own workflows would fail the next pull request, not this one.
    found += [line for line in required_problems(own, workflows) if line not in found]
    found += [
        f'required-steps.json: the retired row of {row["job"]!r} needs a date and a reason'
        for row in own.get('retired', [])
        if not row.get('date') or not row.get('reason')
    ]
    found += route_problems(base, own)
    for route, spec in own['routes'].items():
        named = {*spec['jobs'], *spec.get('selected', [])}
        for title in sorted(named - set(own['workflows'].get(spec['workflow'], {}))):
            found.append(f'required-steps.json: route {route} names {title!r}, which has no entry')
    called = {
        job['uses'].rsplit('/', 1)[1]
        for workflow in workflows.values()
        for job in (workflow.get('jobs') or {}).values()
        if job.get('uses', '').startswith('./.github/workflows/')
    }
    known = {*own['workflows'], *own['other_workflows'], *called}
    found += [
        f'required-steps.json: {filename} is neither on a route nor in other_workflows'
        for filename in sorted(workflows.keys() - known)
    ]
    return found


def read_workflows(folder: Path) -> dict[str, dict]:
    paths = sorted([*folder.glob('*.yml'), *folder.glob('*.yaml')])
    return {path.name: yaml.safe_load(path.read_text(encoding='utf-8')) or {} for path in paths}


def check_required(base: Path) -> int:
    """Check the current directory against the base list at `base`."""
    own = Path('tools/ci/required-steps.json')
    if not own.is_file():
        print(f'ci-shape: the change removes {own}', file=sys.stderr)
        return 1
    lists = [json.loads(path.read_text(encoding='utf-8')) for path in (base, own)]
    found = contract_problems(*lists, read_workflows(Path('.github/workflows')))
    for line in found:
        print(f'ci-shape: {line}', file=sys.stderr)
    if not found:
        print("ci-shape: every required job and step of the base branch's list is in place")
    return 1 if found else 0


def crysta_python_cache_shape(jobs: dict) -> list[str]:
    """The Linux suite gets the producer's checked objects before installing its environment."""
    producer = jobs.get('python-full-cache', {})
    shards = jobs['python-full']
    produced = {step.get('name'): step for step in producer.get('steps', [])}
    consumed = {step.get('name'): step for step in shards.get('steps', [])}
    dependency = 'python-full-cache' in needs(
        shards
    ) and "needs.python-full-cache.result == 'success'" in shards.get('if', '')
    transport = consumed.get("Download this run's prepared Python compiler cache", {})
    install = "Install crysta's environments"
    found = []
    if (
        not dependency
        or producer.get('runs-on') != shards.get('runs-on')
        or producer.get('env') != shards.get('env')
        or producer.get('strategy')
    ):
        found.append(
            'Crysta Linux Python shards must depend on one producer on their own toolchain'
        )
    if (
        producer.get('outputs', {}).get('artifact') != '${{ steps.cache-artifact.outputs.name }}'
        or transport.get('uses') != 'actions/download-artifact@v4'
        or transport.get('with', {}).get('name')
        != '${{ needs.python-full-cache.outputs.artifact }}'
        or install not in consumed
        or list(consumed).index(transport['name']) >= list(consumed).index(install)
    ):
        found.append('Crysta Linux Python shards must restore the exact cache before installation')
    restore = produced.get('Restore the prepared Python compiler cache', {}).get('with', {})
    save = produced.get('Save the exact prepared cache for later runs', {}).get('with', {})
    artifact = produced.get('Keep the prepared compiler objects for the shards', {})
    stored = artifact.get('with', {})
    key = restore.get('key')
    if not key or key != save.get('key'):
        found.append('Crysta Linux Python must restore and save the same exact cache key')
    if (
        artifact.get('uses') != './.github/actions/store'
        or stored.get('artifact') != '${{ steps.cache-artifact.outputs.name }}'
        or not stored.get('ccache')
        or stored.get('path') != transport.get('with', {}).get('path')
    ):
        found.append('Crysta Linux Python must hand on only the checked exact-key compiler cache')
    timeout = shards.get('timeout-minutes')
    if type(timeout) is not int or not 0 < timeout <= 60:
        found.append('Crysta Linux Python shards must finish within an hour including setup')
    suite = consumed.get('Hidden numerical suite with coverage (Python tiers)', {})
    if (
        '--dependencies-only'
        not in produced.get('Prepare the numerical suite dependencies once', {}).get('run', '')
        or type(suite.get('timeout-minutes')) is not int
        or not 0 < suite['timeout-minutes'] < timeout
        or 'cpp-ci suite-coverage' not in suite.get('run', '')
    ):
        found.append('Crysta Linux Python needs shared preparation and a bounded coverage step')
    return found


def crysta_full_shape(workflow: dict, table: dict) -> list[str]:
    """The full Crysta cohorts read their own matrices and select runtime shards."""
    found = []
    counts = table['crysta_python_full']
    groups = {platform: set(parts) for platform, parts in counts.items()}
    if groups != {'Linux': {'others', 'nightly'}, 'macOS': {'others'}} or any(
        type(n) is not int or n < 1 for parts in counts.values() for n in parts.values()
    ):
        found.append('the Crysta Python shard table needs both Linux groups and one for macOS')
    python_jobs = (
        (
            'python-full',
            'python full · Linux · ${{ matrix.group }} ${{ matrix.shard }}',
            'python_full',
        ),
        (
            'full-macos',
            "full · macOS · ${{ matrix.check || format('{0} {1}', matrix.group, matrix.shard) }}",
            'macos_full',
        ),
    )
    jobs = workflow['jobs']
    for key, title, output in python_jobs:
        job = jobs[key]
        matrix = job['strategy']['matrix']
        if (
            job['name'] != title
            or matrix.get('include') != f'${{{{ fromJSON(needs.plan.outputs.{output}) }}}}'
        ):
            found.append(f'{key} must name each shard and use its matrix from {output}')
        suites = [step for step in job['steps'] if 'crysta_tasks.py' in step.get('run', '')]
        if (
            len(suites) != 1
            or (job.get('env', {}) | suites[0].get('env', {})).get('CRYSTA_PYTEST_SHARD')
            != '${{ matrix.shard }}'
        ):
            found.append(f'{key} must pass its shard to Crysta pytest')
    found += crysta_python_cache_shape(jobs)
    return found


def cadence_problems(workflow: dict, schedule: dict) -> list[str]:
    """The fast gate proves the selected Linux work. Full jobs depend on the cadence plan."""
    jobs = workflow['jobs']
    found = []
    fast = jobs.get('fast-gate', {})
    if (
        needs(fast) != {'changes', 'lint', 'build-linux', 'test-linux', 'portable'}
        or fast.get('runs-on') != jobs['build-linux']['runs-on']
        or "needs.changes.outputs.mode == 'fast'" not in fast.get('if', '')
    ):
        found.append('Fast gate must check the Linux build, lint, tests and other compilers')
    found += report_needs(jobs, ['fast-gate'])
    taken = jobs.get('crysta-sdk', {}).get('with', {}).get('platforms', '')
    if "needs.changes.outputs.mode == 'fast' && 'linux-64' ||" not in taken:
        found.append('fast mode must take the Linux archive alone')
    for key in ('build-macos', 'build-windows', 'build-webassembly'):
        if "needs.changes.outputs.mode == 'full'" not in jobs.get(key, {}).get('if', ''):
            found.append(f'{key} must stay off the fast route')
    events = schedule.get('on', schedule.get(True, {}))
    if [row.get('cron') for row in events.get('schedule', [])] != ['0 5 * * *']:
        found.append('the dev schedule must dispatch at 05:00 UTC')
    steps = schedule.get('jobs', {}).get('dispatch', {}).get('steps', [])
    if not any('--ref dev -f scheduled=true' in step.get('run', '') for step in steps):
        found.append('the schedule must dispatch the full workflow on dev')
    if not any('crysta-pin.yml' in step.get('run', '') for step in steps):
        found.append('the weekly schedule must dispatch crysta-pin.yml on dev')
    return found


def main(argv: list[str]) -> int:
    if argv[:1] == ['--required'] and len(argv) == 2:
        return check_required(Path(argv[1]))
    path = Path(argv[0]) if argv else WORKFLOWS / 'ci.yml'
    table = json.loads(TABLE.read_text(encoding='utf-8'))
    workflow = yaml.safe_load(path.read_text(encoding='utf-8'))
    found = problems(workflow, table)
    found += late_parts(workflow, table)
    schedule = yaml.safe_load((WORKFLOWS / 'dev-nightly.yml').read_text(encoding='utf-8'))
    found += cadence_problems(workflow, schedule)
    workflow_paths = set(WORKFLOWS.glob('*.yml')) | set(WORKFLOWS.glob('*.yaml'))
    workflow_paths.update(WORKFLOWS / filename for filename in PUBLICATION_ENVIRONMENTS)
    for publisher in sorted(workflow_paths):
        workflow = yaml.safe_load(publisher.read_text(encoding='utf-8')) or {}
        found += publication_problems(publisher.name, workflow)
        found += source_key_problems(publisher.name, workflow)
        found += preview_problems(publisher.name, workflow)
        found += runner_problems(publisher.name, workflow)
        found += runner_timeouts(publisher.name, workflow)
    found += crysta_path_problems(read_workflows(WORKFLOWS))
    found += recipe_input_problems(read_workflows(WORKFLOWS))
    crysta = ROOT / '.github/workflows/crysta.yml'
    found += crysta_full_shape(yaml.safe_load(crysta.read_text(encoding='utf-8')), table)
    tasks = tomllib.loads((ROOT / 'pixi.toml').read_text(encoding='utf-8'))['tasks']
    task = tasks.get('group-app')
    command = task.get('cmd') if isinstance(task, dict) else None
    activation = ['pixi', 'run', '-e', 'app', '--skip-deps', 'python', '-m', 'pytest']
    if not isinstance(command, list) or command[: len(activation)] != activation:
        found.append('the app group must run Python in the locked display environment')
    for line in found:
        print(f'ci-shape: {line}', file=sys.stderr)
    if not found:
        print(f'ci-shape: checked the declared workflow graph for {", ".join(table["shards"])}')
    return 1 if found else 0


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
