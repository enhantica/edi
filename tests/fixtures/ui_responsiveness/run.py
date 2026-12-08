"""Collect fresh driver traces from the current built app; never compile a host."""

import argparse
import hashlib
import json
import os
import re
import subprocess
from pathlib import Path

from tests.fixtures.ui_responsiveness.content_contract import content_expectations
from tests.fixtures.ui_responsiveness.generate import full_scan, tab_scan
from tests.fixtures.ui_responsiveness.tab_inventory import SCENARIO, declared_tabs, scenario_steps

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CONTRACT = json.loads((HERE / 'contract.json').read_text())


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def scenario_trace(folder, key, status):
    lines = (folder / 'app.log').read_text().splitlines()
    prefix = CONTRACT['prefix']
    records = [json.loads(line.split(prefix, 1)[1]) for line in lines if prefix in line]
    trace = folder / 'trace.jsonl'
    # Retain partial traces for diagnosis. Only successful runs enter the manifest.
    if records:
        trace.write_text(''.join(json.dumps(row) + '\n' for row in records))
    if status:
        diagnostics = '\n'.join([line for line in lines if prefix not in line][-20:])
        raise RuntimeError(
            f'The actual UI scenario failed: {key} (exit {status})\n'
            f'{diagnostics or "No App diagnostics were recorded."}'
        )
    if not records:
        raise RuntimeError('The actual app emitted no UI observations: ' + key)
    return trace


def save_tab_report(app, project, folder):
    """Populate Report Info with a real saved-report record."""
    settings = folder / 'settings'
    settings.mkdir(parents=True)
    env = {
        **os.environ,
        'XDG_CONFIG_HOME': str(settings),
        'XDG_DATA_HOME': str(settings),
        'OMP_NUM_THREADS': '1',
        'EDI_UI_TRACE': '0',
        'EDI_DEMO_SCAN_PROJECT': str(project),
    }
    log = folder / 'app.log'
    with log.open('w') as stream:
        result = subprocess.run(
            [str(app), '--demo', str(folder / 'images'), '--demo-only', 'save-watchdog-report'],
            env=env,
            stdout=stream,
            stderr=subprocess.STDOUT,
            check=False,
            timeout=180,
        )
    if result.returncode:
        diagnostics = '\n'.join(log.read_text().splitlines()[-20:])
        raise RuntimeError(
            f'Could not save the staged report (exit {result.returncode}):\n{diagnostics}'
        )
    if '_report_file.' not in (project / 'reports' / 'report.edi').read_text():
        raise ValueError('The App did not register the staged Report Info record')


def collect_run(app, output, project, name, control, manifest):
    """Keep a failed run's trace available without issuing a successful manifest entry."""
    key = name + ('-control' if control else '')
    folder = output / key
    settings = folder / 'settings'
    settings.mkdir(parents=True)
    env = {
        **os.environ,
        'EDI_STALL_PROBE': '1',
        'EDI_UI_TRACE': '1',
        'XDG_CONFIG_HOME': str(settings),
        'XDG_DATA_HOME': str(settings),
        'OMP_NUM_THREADS': '1',
        'EDI_DEMO_SCAN_PROJECT': str(project),
        'EDI_UI_TAB_INVENTORY': json.dumps(manifest['tab_inventory']),
        'EDI_UI_TAB_CONTENT_EXPECTATIONS': json.dumps(manifest['tab_content_expectations']),
    }
    env.pop('EDI_STALL_PROBE_STACKS', None)
    env.pop('EDI_UI_BLOCK_MS', None)
    if control:
        env['EDI_UI_BLOCK_MS'] = '150'
    with (folder / 'app.log').open('w') as stream:
        result = subprocess.run(
            [str(app), '--demo', str(folder / 'images'), '--demo-only', name],
            env=env,
            stdout=stream,
            stderr=subprocess.STDOUT,
            timeout=1200,
            check=False,
        )
    trace = scenario_trace(folder, key, result.returncode)
    manifest['runs'][key] = {
        'path': str(trace.relative_to(output)),
        'sha256': digest(trace),
    }


def collect(app, output, scan, series, *, archive=None):
    """Run the declared scenarios and their GUI-blocking controls separately."""
    app = app.resolve()
    output = output.resolve()
    scan = scan.resolve() if scan is not None else None
    series = series.resolve()
    source = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    markers = set(re.findall(rb'edi-build-commit:([0-9a-f]{40})([^\n]*)\n', app.read_bytes()))
    if markers != {(source.encode(), b'')}:
        raise ValueError('The app must carry exactly the clean current source build identity')
    output.mkdir(parents=True, exist_ok=False)
    if archive is not None:
        scan = full_scan(archive, output / 'full-input')
    if scan is None:
        raise ValueError('A scan project or the original nightly archive is required')
    fitted_scan = tab_scan(scan, output / 'tab-input')
    manifest = {
        'schema': 1,
        'source': source,
        'binary': str(app),
        'binary_sha256': digest(app),
        'full_scan': archive is not None,
        'archive_sha256': json.loads((HERE / 'scan-source.json').read_text())['archive_sha256']
        if archive is not None
        else None,
        'runs': {},
        'tab_inventory': declared_tabs(ROOT),
    }
    manifest['tab_content_expectations'] = content_expectations(manifest['tab_inventory'], ROOT)
    failures = []
    for name in scenario_steps(ROOT):
        if name == SCENARIO:
            # Both measured tab runs open the same saved-report records.
            try:
                save_tab_report(app, fitted_scan, output / 'tab-report')
            except (RuntimeError, ValueError, subprocess.SubprocessError) as error:
                failures.append(f'{name} setup: {error}')
                continue
        project = {'e58-series': series, SCENARIO: fitted_scan}.get(name, scan)
        for control in (False, True):
            try:
                collect_run(app, output, project, name, control, manifest)
            except (RuntimeError, ValueError, subprocess.SubprocessError) as error:
                key = name + ('-control' if control else '')
                failures.append(f'{key}: {error}')
    if digest(app) != manifest['binary_sha256']:
        raise RuntimeError('The app changed during observation')
    (output / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n')
    if failures:
        raise RuntimeError('\n'.join(failures))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--app', type=Path, required=True)
    parser.add_argument('--output', type=Path, required=True)
    parser.add_argument('--scan', type=Path)
    parser.add_argument('--series', type=Path, required=True)
    parser.add_argument('--archive', type=Path)
    options = parser.parse_args()
    collect(
        options.app,
        options.output,
        options.scan,
        options.series,
        archive=options.archive,
    )
