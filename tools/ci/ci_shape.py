# SPDX-License-Identifier: BSD-3-Clause
"""Check that each platform of tools/ci/ci-shards.json has one job shape in ci.yml (ADR-0121).

    python3 tools/ci/ci_shape.py [WORKFLOW]

Each platform P has `build · P`, `test · P · <shard>` over the shards the `changes` job gives it,
`static · P · <shard>` beside the build, and `report · P` after all of them. The run-wide `Report`
job needs every one of these jobs.
Prints each problem and exits 1.
"""

from __future__ import annotations

import json
import re
import sys
import tomllib
from pathlib import Path

import yaml

ROOT = Path(__file__).resolve().parents[2]
TABLE = ROOT / 'tools/ci/ci-shards.json'
WORKFLOWS = ROOT / '.github/workflows'
PUBLICATION_ENVIRONMENTS = {
    'installers.yml': {'publish-installers': 'testing-feed'},
    'pages.yml': {'publish-docs': 'public-site', 'publish-wasm': 'public-site'},
    'release-publish.yml': {'publish-downloads': 'public-site'},
}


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


def sdk_build(spec: dict, platform: str) -> list[str]:
    """Native builds only start after the SDK for their platform is ready."""
    sdk = f'sdk-{platform}'
    success = f"&& needs.{sdk}.result == 'success' &&"
    if sdk not in needs(spec) or success not in spec.get('if', ''):
        return [f'build-{platform} must require a successful {sdk}']
    return []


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


def moc_handoff(spec: dict, static: str, moc: str) -> list[str]:
    steps = spec.get('steps') or []
    verified = [step for step in steps if 'moc_artifact.py restore' in step.get('run', '')]
    if needs(spec) != {'changes', moc} or len(verified) != 1:
        return [f'{static} must verify the shared generated moc files from {moc}']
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
    changes = jobs.get('changes') or {}
    plan = next((step for step in changes.get('steps', []) if step.get('id') == 'macos-plan'), {})
    found = []
    if (
        changes.get('if')
        or plan.get('env', {}).get('REPLAY_SOURCE') != '${{ inputs.replay_app_from }}'
        or 'nightly_run=false' not in plan.get('run', '')
        or "needs.changes.outputs.nightly_run == 'false'" not in replay.get('if', '')
    ):
        found.append('an app replay must resolve the shared pin and skip ordinary builds')
    steps = replay.get('steps') or []
    downloads = [
        step.get('with') or {} for step in steps if 'download-artifact' in step.get('uses', '')
    ]
    required = {
        ('build/earlier-app', '${{ steps.producer.outputs.artifact }}'),
        ('crysta-sdk-archives', 'edi-crysta-sdk-${{ matrix.sdk }}'),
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


def runner_timeouts(filename: str, workflow: dict) -> list[str]:
    """Every runner job has a positive timeout within the hosted runner limit."""
    found = []
    for key, job in workflow.get('jobs', {}).items():
        if 'runs-on' not in job:
            continue
        timeout = job.get('timeout-minutes')
        limits = [timeout]
        if (filename, key) == ('crysta-sdk.yml', 'build') and isinstance(timeout, str):
            # The SDK build chooses a constant by platform, with a final default.
            matrix = r"\$\{\{ (?:matrix\.platform == '[a-z0-9-]+' && \d+ \|\| )+\d+ }}"
            if re.fullmatch(matrix, timeout):
                limits = [
                    int(limit) for limit in re.findall(r'(?:&& |\|\| )(\d+)(?= |})', timeout)
                ]
        if not limits or any(type(limit) is not int or not 0 < limit < 360 for limit in limits):
            found.append(
                f'{filename}: {key} needs an explicit timeout below the hosted runner limit'
            )
    return found


def problems(workflow: dict, table: dict) -> list[str]:  # noqa: PLR0915
    """Every way ci.yml departs from the shape the table asks for."""
    jobs = workflow.get('jobs') or {}
    outputs = (jobs.get('changes') or {}).get('outputs') or {}
    found = []
    if set(table.get('static', [])) != set(table['shards']):
        found.append('every platform in the shard table needs a static cohort')

    def bounded(key: str) -> None:
        timeout = jobs.get(key, {}).get('timeout-minutes')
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
            found += sdk_build(jobs[build], p)
            found += desktop_reuse(jobs[build], platform)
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
            moc = f'moc-{p}'
            job(moc, f'moc · {platform}', {'changes', f'sdk-{p}'})
            bounded(moc)
            platform_jobs.append(moc)
            found += moc_handoff(jobs.get(static, {}), static, moc)
        job(report, f'report · {platform}', set(keys))
        platform_jobs += [*keys, report]
    found += report_needs(jobs, [*platform_jobs, 'replay-app'])
    found += app_replay_problems(jobs)
    for key in ('system', 'system-macos'):
        bounded(key)
    web_static = jobs.get('static-webassembly', {}).get('steps', [])
    if not any('tools/ci/wasm_static.py' in step.get('run', '') for step in web_static):
        found.append('WebAssembly static checks must run the browser startup syntax check')
    return found


def crysta_full_shape(workflow: dict, table: dict) -> list[str]:
    """The full Crysta cohorts read their own matrices and select runtime shards."""
    found = []
    counts = table['crysta_python_full']
    if set(counts) != {'Linux', 'macOS'} or any(
        set(groups) != {'others', 'nightly'}
        or any(type(n) is not int or n < 1 for n in groups.values())
        for groups in counts.values()
    ):
        found.append('the Crysta Python shard table needs positive counts per platform and group')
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
    runner = jobs['full-macos']['runs-on']
    guards = (
        "vars.EDI_MAC_MINI_ENABLED == 'true'",
        "github.repository == 'enhantica/edi'",
        "matrix.check == 'cpp'",
        "(github.ref == 'refs/heads/dev' || github.ref == 'refs/heads/main')",
        "github.event_name == 'push' || github.event_name == 'schedule' ||",
        "github.event_name == 'workflow_dispatch')",
        '["self-hosted","macOS","mac-mini"]',
        '["macos-15"]',
    )
    if 'pull_request' in runner or not all(guard in runner for guard in guards):
        found.append(
            'Crysta macOS C++ runner needs the fixed trusted Mac mini route with hosted fallback'
        )
    return found


def macos_reuse_shape(workflow: dict, table: dict, spec: dict) -> list[str]:
    """The evidence manifest follows the macOS matrix and the gates it can reuse."""
    jobs = workflow['jobs']
    report = 'report · macOS'
    expected = {
        'build': {'build · macOS'},
        'app': {
            report,
            *(
                f'test · macOS · {n}/{table["shards"]["macOS"]}'
                for n in range(1, table['shards']['macOS'] + 1)
            ),
        },
        'static': {
            report,
            'moc · macOS',
            *(
                f'static · macOS · {n}/{table["static_shards"]["macOS"]}'
                for n in range(1, table['static_shards']['macOS'] + 1)
            ),
        },
    }
    found = []
    roles = {'build': ('build', 'sdk'), 'app': ('test',), 'static': ('moc', 'static')}
    for group, names in expected.items():
        required = spec['groups'][group]['steps']
        if required.keys() != names:
            found.append(f'macOS {group} receipt does not cover its whole job matrix')
        found.extend(
            f'{role}-macos does not consume the {group} plan'
            for role in roles[group]
            if f"needs.changes.outputs.macos_{group} != 'false'" not in jobs[f'{role}-macos']['if']
        )
        for name, gates in required.items():
            role = name.split(' · ', 1)[0]
            declared = {step.get('name') for step in jobs[f'{role}-macos']['steps']}
            if not set(gates) <= declared:
                found.append(f'macOS receipt for {name} has a step absent from the job')
    return found


def main(argv: list[str]) -> int:
    path = Path(argv[0]) if argv else WORKFLOWS / 'ci.yml'
    table = json.loads(TABLE.read_text(encoding='utf-8'))
    workflow = yaml.safe_load(path.read_text(encoding='utf-8'))
    found = problems(workflow, table)
    macos = json.loads((TABLE.parent / 'macos-ci.json').read_text(encoding='utf-8'))
    found += macos_reuse_shape(workflow, table, macos)
    workflow_paths = set(WORKFLOWS.glob('*.yml')) | set(WORKFLOWS.glob('*.yaml'))
    workflow_paths.update(WORKFLOWS / filename for filename in PUBLICATION_ENVIRONMENTS)
    for publisher in sorted(workflow_paths):
        workflow = yaml.safe_load(publisher.read_text(encoding='utf-8')) or {}
        found += publication_problems(publisher.name, workflow)
        found += runner_timeouts(publisher.name, workflow)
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
