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


def problems(workflow: dict, table: dict) -> list[str]:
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
        if static in jobs and needs(jobs[static]) != {'changes'}:
            found.append(f'{static} must start beside the build and tests')
        job(report, f'report · {platform}', set(keys))
        platform_jobs += [*keys, report]
    report_all = needs(jobs.get('report') or {})
    found.extend(f'Report does not need {key}' for key in platform_jobs if key not in report_all)
    for key in ('system', 'system-macos'):
        bounded(key)
    web_static = jobs.get('static-webassembly', {}).get('steps', [])
    if not any('tools/ci/wasm_static.py' in step.get('run', '') for step in web_static):
        found.append('WebAssembly static checks must run the browser startup syntax check')
    return found


def main(argv: list[str]) -> int:
    path = Path(argv[0]) if argv else ROOT / '.github/workflows/ci.yml'
    table = json.loads(TABLE.read_text(encoding='utf-8'))
    found = problems(yaml.safe_load(path.read_text(encoding='utf-8')), table)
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
