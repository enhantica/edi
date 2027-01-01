"""gate 1: freeze the CLI's fits, never an app/FitJob result.

Run with the pinned default environment after core-build. Every registered single/joint
project is fitted on a disposable copy, including non-executing projects. The committed
inputs are hashed and never edited. Full machine reports retain the CLI precision.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import math
import runpy
import shutil
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import edi
import yaml

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
has_measured_data = runpy.run_path(str(HERE / 'declarations.py'))['has_measured_data']


def arguments():
    args = argparse.ArgumentParser(description=__doc__)
    selection = args.add_mutually_exclusive_group()
    selection.add_argument(
        '--only', help='append one newly registered project; retain existing oracles'
    )
    selection.add_argument(
        '--update', help='update one changed registered project; retain other oracles'
    )
    selection.add_argument(
        '--refit',
        action='store_true',
        help='fit every project the reference names again, as after an engine change',
    )
    selection.add_argument(
        '--saved',
        action='store_true',
        help='renew only the saved factors, where the save writes other digits of the same fit',
    )
    args.add_argument(
        '--input-project', help='author one new registered case from its independent fixture input'
    )
    args = args.parse_args()
    args.case_id = args.only or args.update
    if args.input_project and not args.only:
        raise ValueError('an independent authoring input requires exactly one new registered case')
    authored = (ROOT / args.input_project).resolve() if args.input_project else None
    if authored is not None:
        authored.relative_to(ROOT)
        if not (authored / 'project.edi').is_file():
            raise ValueError('the independent authoring input must be a complete local project')
    args.input_path = authored
    return args


def main():
    args = arguments()
    linked_engine_source = (
        (Path(sys.modules['edi._edi'].__file__).resolve().parents[2] / '.crysta-linked-sha')
        .read_text()
        .strip()
    )
    head = subprocess.check_output(['git', 'rev-parse', 'HEAD'], cwd=ROOT, text=True).strip()
    if args.refit:
        refit(linked_engine_source, head)
        return
    if args.saved:
        renew_saved()
        return
    registry = yaml.safe_load((ROOT / 'docs/user/cli/projects.yml').read_text())
    manifest = {
        'reference': 'python -m edi fit <private-copy> --report machine --verbosity full',
        'edi_sha': head,
        'crysta_sdk': linked_engine_source,
        'cases': [],
    }
    if args.case_id:
        manifest = json.loads((HERE / 'cli.json').read_text())
        if args.only and args.only in {row['id'] for row in manifest['cases']}:
            raise RuntimeError('append-only generation refuses replacing an existing CLI oracle')
    with tempfile.TemporaryDirectory(prefix='cli-fit-reference-') as temporary:
        for entry in registry['projects']:
            if args.case_id and entry['id'] != args.case_id:
                continue
            source = args.input_path or ROOT / 'docs/user/cli' / entry['id'] / 'project'
            if args.update:
                require_changed_input(manifest, args.update, source)
            if not has_measured_data(source):
                continue  # Calculation-only projects have no fit-result category to capture.
            mode = str(edi.Project.load(str(source)).fitting_mode)
            if mode not in {'single', 'joint'}:
                continue
            print(f'CLI oracle: {entry["id"]} ({mode})', flush=True)
            row, private = fitted(entry['id'], source, mode, Path(temporary))
            if args.case_id:
                row |= {'edi_sha': head, 'crysta_build_commit': linked_engine_source}
            if args.update:
                row['classification'] = (
                    'CLI wiring regression pin, not an independent physics oracle'
                )
                row['saved_agreement'] = saved_agreement(private)
                manifest['cases'] = [
                    row if old['id'] == args.update else old for old in manifest['cases']
                ]
            else:
                manifest['cases'].append(row)
    write_artifacts(manifest, args.case_id, args.input_path)
    print(f'CLI oracle complete: {len(manifest["cases"])} projects', flush=True)


def fitted(case_id, source, mode, folder):
    """The command line's fit of a private copy of one project, and that copy."""
    private = folder / case_id
    shutil.copytree(source, private)
    capture = private / 'parameters.json'
    # Trace the CLI's own step from the fit to the save, which rounds the values: no extra fit.
    wrapper = """
import edi, json, runpy, sys
from pathlib import Path
capture = Path(sys.argv.pop(1))
def capture_fitted(frame, event, _result):
    if (event == 'call' and frame.f_code.co_name == 'keep'
            and frame.f_globals.get('__package__') == 'edi'):
        project = frame.f_locals['project']
        rows = [{'value': float(p.value), 'uncertainty': p.uncertainty,
                 'free': bool(p.free)} for p in project.parameters]
        capture.write_text(json.dumps(rows))
sys.settrace(capture_fitted)
runpy.run_module('edi', run_name='__main__')
"""
    command = [
        sys.executable,
        '-c',
        wrapper,
        str(capture),
        'fit',
        str(private),
        '--report',
        'machine',
        '--verbosity',
        'full',
    ]
    run = subprocess.run(
        command, cwd=ROOT, text=True, capture_output=True, timeout=1800, check=False
    )
    if run.returncode:
        raise RuntimeError(f'CLI reference refused {case_id}: {run.stdout}\n{run.stderr}')
    record = dict(line.split('=', 1) for line in run.stdout.splitlines())
    if record['mode'] != mode or not record.get('status'):
        raise RuntimeError(f'CLI reference omitted mode/status for {case_id}')
    inputs = {
        p.relative_to(source).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in sorted(source.rglob('*'))
        if p.is_file()
    }
    (HERE / (case_id + '.record')).write_text(run.stdout)
    row = {
        'id': case_id,
        'path': source.relative_to(ROOT).as_posix(),
        'mode': mode,
        'minimizer': 'crysta (' + record['descent'] + ')',
        'inputs_sha256': inputs,
        'record': record,
        # A warning names the file it comes from: told from the repository, as this file is public.
        'stderr': run.stderr.replace(f'{ROOT}/', ''),
        'parameters': json.loads(capture.read_text()),
    }
    return row, private


def refit(engine, head):
    """Every named project's fit by this build, in the reference's order."""
    manifest = json.loads((HERE / 'cli.json').read_text())
    with tempfile.TemporaryDirectory(prefix='cli-fit-reference-') as temporary:

        def again(old):
            source = ROOT / old['path']
            mode = str(edi.Project.load(str(source)).fitting_mode)
            row, private = fitted(old['id'], source, mode, Path(temporary))
            row['classification'] = 'CLI wiring regression pin, not an independent physics oracle'
            row['saved_agreement'] = saved_agreement(private)
            shutil.rmtree(private)
            print(f'CLI oracle: {old["id"]} ({mode})', flush=True)
            return row

        with ThreadPoolExecutor(4) as pool:
            manifest['cases'] = list(pool.map(again, manifest['cases']))
    write_artifacts(manifest | {'edi_sha': head, 'crysta_sdk': engine})
    print(f'CLI oracle complete: {len(manifest["cases"])} projects', flush=True)


def renew_saved():
    """Renew the saved factors, and the input checksums, of the fixed projects; no fit changes.

    The factors are regression pins of edi's own save. A fit that ends elsewhere than the
    reference is refused, as is an input that holds other values than the one it was fitted from.
    """
    manifest = json.loads((HERE / 'cli.json').read_text())
    with tempfile.TemporaryDirectory(prefix='cli-fit-reference-') as temporary:

        def again(row):
            source = ROOT / 'tests/fixtures/projects' / row['id'] / 'project'
            private = Path(temporary) / row['id']
            shutil.copytree(source, private)
            command = [sys.executable, '-m', 'edi', 'fit', str(private), '--report', 'machine']
            run = subprocess.run(
                command, cwd=ROOT, text=True, capture_output=True, timeout=1800, check=True
            )
            record = dict(line.split('=', 1) for line in run.stdout.splitlines())
            for key in ('iterations', 'status'):
                if record[key] != row['record'][key]:
                    raise RuntimeError(f'{row["id"]}: the fit has another {key}')
            for key in ('reduced_chi_square', 'rwp'):
                if not math.isclose(float(record[key]), float(row['record'][key]), rel_tol=5e-9):
                    raise RuntimeError(f'{row["id"]}: the fit ends at another {key}')
            saved = saved_agreement(private)
            shutil.rmtree(private)
            return saved, {
                name: hashlib.sha256((source / name).read_bytes()).hexdigest()
                for name in row['inputs_sha256']
            }

        rows = manifest['cases']
        with ThreadPoolExecutor(2) as pool:
            for row, (saved, inputs) in zip(rows, pool.map(again, rows), strict=True):
                if 'saved_agreement' in row and saved != row['saved_agreement']:
                    print(f'{row["id"]}: {row["saved_agreement"]} -> {saved}', flush=True)
                    row['saved_agreement'] = saved
                if inputs != row['inputs_sha256']:
                    print(f'{row["id"]}: other input checksums', flush=True)
                    row['inputs_sha256'] = inputs
    (HERE / 'cli.json').write_text(json.dumps(manifest, indent=2) + '\n')


def saved_agreement(project):
    keys = ('reduced_chi_square', 'prof_wr_factor')
    fields = dict(
        line.removeprefix('_fit_result.').split(maxsplit=1)
        for line in (project / 'analysis/analysis.edi').read_text().splitlines()
        if line.startswith(tuple(f'_fit_result.{key} ' for key in keys))
    )
    if fields.keys() != set(keys):
        raise ValueError('The CLI save must retain both rounded agreement factors')
    return {key: fields[key] for key in keys} | saved_banks(project)


def saved_banks(project):
    """The weighted factor of each dataset of a joint fit, as the save rounds it."""
    lines = (project / 'analysis/analysis.edi').read_text().splitlines()
    tags = [line for line in lines if line.startswith('_fit_result_bank.')]
    if not tags:
        return {}
    first = lines.index(tags[-1]) + 1
    rows = [line.split() for line in lines[first : lines.index('', first)]]
    name, factor = (
        tags.index(f'_fit_result_bank.{key}') for key in ('experiment_id', 'prof_wr_factor')
    )
    if len(rows) == 1:
        return {}  # its factor is the fit's own
    return {f'bank.{row[name]}.rwp': row[factor] for row in rows}


def require_changed_input(manifest, case_id, source):
    original = [row for row in manifest['cases'] if row['id'] == case_id]
    inputs = {
        path.relative_to(source).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
        for path in sorted(source.rglob('*'))
        if path.is_file()
    }
    if len(original) != 1 or original[0]['inputs_sha256'] == inputs:
        raise ValueError('CLI update requires exactly one existing case with changed inputs')


def write_artifacts(manifest, case_id=None, authoring_input=None):
    """Write captured records; validate a new independent input without another fit."""
    if case_id is not None:
        row = next(row for row in manifest['cases'] if row['id'] == case_id)
        row['classification'] = 'CLI wiring regression pin, not an independent physics oracle'
    if authoring_input is not None:
        row = next(row for row in manifest['cases'] if row['id'] == case_id)
        inputs = {
            p.relative_to(authoring_input).as_posix(): hashlib.sha256(p.read_bytes()).hexdigest()
            for p in sorted(authoring_input.rglob('*'))
            if p.is_file()
        }
        if inputs != row['inputs_sha256']:
            raise ValueError('captured CLI inputs must match the independent authoring project')
        row['path'] = f'docs/user/cli/{case_id}/project'
        row['authoring_input'] = authoring_input.relative_to(ROOT).as_posix()
    (HERE / 'cli.json').write_text(json.dumps(manifest, indent=2) + '\n')
    # Standard-library-only C++ expectations, usable without JSON or Qt in the core tier.
    lines = [
        '#pragma once',
        '#include <map>',
        '#include <string>',
        '#include <vector>',
        'namespace e05_t1_fixture {',
        'struct Case { std::string id, path, mode; std::map<std::string, std::string> record; };',
        'inline std::vector<Case> cases() { return {',
    ]
    for row in manifest['cases']:
        fields = ','.join(
            '{' + json.dumps(k) + ',' + json.dumps(v) + '}' for k, v in row['record'].items()
        )
        lines.append(
            '{'
            + ','.join(json.dumps(row[k]) for k in ('id', 'path', 'mode'))
            + ',{'
            + fields
            + '}},'
        )
    lines.extend(['}; }', '}'])
    (HERE / 'cli.hpp').write_text('\n'.join(lines) + '\n')


if __name__ == '__main__':
    main()
