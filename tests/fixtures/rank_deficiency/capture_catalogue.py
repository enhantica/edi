"""Capture regression pins from the committed SDK before the rank-diagnostic change.

Run in edi's default environment after installing the exact pinned SDK. This is
a regression baseline, never an independent diffraction-accuracy reference.
The earlier CLI captures describe older model and minimizer contracts; they are
retained unchanged. This baseline uses each current example's declared recipe.
Each surface keeps its own pin: the native engine and consumer can select
different existing model columns, as the Taurine catalogue witness demonstrates.
"""

import hashlib
import json
import subprocess
from pathlib import Path
from tempfile import TemporaryDirectory

from tests.fixtures.e05_t1.iteration_record import cli_environment
from tests.fixtures.rank_deficiency.catalogue import BASELINE, INPUTS, ROOT, materialize
from tests.fixtures.tutorial_cases.pins import machine_values

EDI_BASE = '63a28d29b77d23d4704a4ec51424427e6ce009df'
SDK_BASE = '3f789efdac8f387097a312fd58c42d870d5645a0'


def main():
    prefix = ROOT / 'build/crysta-prefix'
    if (prefix / '.crysta-sha').read_text().strip() != SDK_BASE:
        raise ValueError('Regression capture requires the exact pre-change SDK')
    if (ROOT / 'build/ci/.crysta-linked-sha').read_text().strip() != SDK_BASE:
        raise ValueError('The consumer capture must link the exact pre-change SDK')
    changed = subprocess.check_output(
        ['git', 'diff', '--name-only', EDI_BASE, '--', '.', ':(exclude)tests/**'],
        cwd=ROOT,
        text=True,
    )
    if changed.strip():
        raise ValueError(
            'Regression capture requires the unchanged pre-change product and examples'
        )
    output = {
        'classification': 'Regression pins only; no diffraction-accuracy claim',
        'edi_input_commit': EDI_BASE,
        'crysta_sdk_commit': SDK_BASE,
        'surfaces': {'engine': 'installed SDK CLI', 'consumer': 'edi native CLI'},
        'tolerance_source': 'tests/fixtures/e05_t1/README.md machine-record parity bounds',
        'cases': [],
    }
    with TemporaryDirectory() as work:
        for case in INPUTS:
            print(case['id'], flush=True)
            source = materialize(Path(work) / case['id'], case)
            parameters = {}
            counts = {}
            for surface, command, report in [
                ('engine', prefix / 'bin/crysta', []),
                ('consumer', ROOT / 'build/ci/cli/easydiffraction', ['--report', 'machine']),
            ]:
                run = subprocess.run(
                    [str(command), 'fit', str(source), '--dry', '--verbosity', 'full', *report],
                    env=cli_environment(),
                    text=True,
                    capture_output=True,
                    check=True,
                    timeout=1800,
                )
                record = machine_values(run.stdout)
                counts[surface] = int(record['n_free'])
                parameters[surface] = {
                    key: value
                    for key, value in record.items()
                    if key.startswith('param.') and key.endswith(('.value', '.uncertainty'))
                }
            output['cases'].append({
                'id': case['id'],
                'path': case['path'],
                'inputs_sha256': {
                    path.relative_to(source).as_posix(): hashlib.sha256(
                        path.read_bytes()
                    ).hexdigest()
                    for path in sorted(source.rglob('*'))
                    if path.is_file()
                },
                'n_free': counts,
                'parameters': parameters,
            })
    BASELINE.write_text(json.dumps(output, indent=2, allow_nan=False) + '\n')


if __name__ == '__main__':
    main()
