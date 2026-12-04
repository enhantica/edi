# SPDX-License-Identifier: BSD-3-Clause
"""Check the platform graph (ADR-0121) and the testing feed publisher (ADR-0071).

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
    app_group = ['pixi', 'run', '--skip-deps', 'group-app']
    if platform in {'Linux', 'macOS'} and not any(
        step.get('run', '').split() == app_group for step in steps
    ):
        found.append(f'{platform}: the test shard must run the app group on the retained build')
    return found


def sdk_build(spec: dict, platform: str) -> list[str]:
    """Native builds only start after the SDK for their platform is ready."""
    sdk = f'sdk-{platform}'
    success = f"&& needs.{sdk}.result == 'success' &&"
    if sdk not in needs(spec) or success not in spec.get('if', ''):
        return [f'build-{platform} must require a successful {sdk}']
    return []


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
        job(test, f'test · {platform}', {build}, shards)
        bounded(test)
        if test in jobs:
            found += handoff(jobs[test], platform)
        keys = [build, test, static]
        job(static, f'static · {platform}', {'changes'}, shards)
        bounded(static)
        if p != 'webassembly':
            moc = f'moc-{p}'
            job(moc, f'moc · {platform}', {'changes', f'sdk-{p}'})
            bounded(moc)
            platform_jobs.append(moc)
            found += moc_handoff(jobs.get(static, {}), static, moc)
        job(report, f'report · {platform}', set(keys))
        platform_jobs += [*keys, report]
    found += report_needs(jobs, platform_jobs)
    for key in ('system', 'system-macos'):
        bounded(key)
    web_static = jobs.get('static-webassembly', {}).get('steps', [])
    if not any('tools/ci/wasm_static.py' in step.get('run', '') for step in web_static):
        found.append('WebAssembly static checks must run the browser startup syntax check')
    return found


def main(argv: list[str]) -> int:
    path = Path(argv[0]) if argv else WORKFLOWS / 'ci.yml'
    table = json.loads(TABLE.read_text(encoding='utf-8'))
    found = problems(yaml.safe_load(path.read_text(encoding='utf-8')), table)
    workflow_paths = set(WORKFLOWS.glob('*.yml')) | set(WORKFLOWS.glob('*.yaml'))
    workflow_paths.update(WORKFLOWS / filename for filename in PUBLICATION_ENVIRONMENTS)
    for publisher in sorted(workflow_paths):
        workflow = yaml.safe_load(publisher.read_text(encoding='utf-8')) or {}
        found += publication_problems(publisher.name, workflow)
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
