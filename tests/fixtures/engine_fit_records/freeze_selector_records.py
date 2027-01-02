"""Capture exact selector parity pins without replacing the historical records."""

import hashlib
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

from tests.conftest import (
    calculator_load_warning,
    corpus_case_dir,
    crysta_reference_prefix,
    output_about,
)
from tests.fixtures.correlations.machine_record import without_pair_count

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).parent


def fields(raw):
    return dict(line.split('=', 1) for line in raw.splitlines())


def engine_fields(prefix, args):
    engine = subprocess.run(
        [str(prefix / 'bin/crysta'), *args], text=True, capture_output=True, check=True
    )
    return fields(engine.stdout)


def receipt_row(current, expected, independent, selected):
    own = fields(current)
    assert all(independent[name] == own[name] for name in own if name in independent), (
        'Every line that edi and the engine program share is the same'
    )
    assert own['status'] == 'done' and own['converged'] == 'true', (
        'Each way of descent reaches the minimum from this start'
    )
    changes = {}
    if selected != 'ladder':
        changes = quantity_changes(current, expected, independent, selected)
    return {'record': current, 'quantity_changes': changes}


def quantity_changes(current, expected, independent, selected):
    changes = {}
    actual = fields(current)
    variant = 'multistart-prune' if selected == 'fast_descent_and_ladder' else 'fast-descent'
    for key, spec in expected[variant]['quantities'].items():
        value = float(actual[key])
        assert value == float(independent[key]), (
            'Current edi numerical pins must equal the matching independent engine CLI exactly'
        )
        bound = max(spec['tol_abs'] or 0, (spec['tol_rel'] or 0) * abs(spec['value']))
        assert abs(value - spec['value']) <= bound, (
            'The capture must stay inside every unchanged engine corpus reference or regression '
            'bound'
        )
        if value != spec['value']:
            assert spec['kind'] == 'regression-pin', (
                'An independent correctness reference cannot be re-pinned'
            )
            changes[key] = [spec['value'], value]
    return changes


def main():
    source = corpus_case_dir('cosio-d20-s1')
    expected_bytes = (source / 'expected.json').read_bytes()
    expected = json.loads(expected_bytes)['variants']
    prefix = crysta_reference_prefix()
    receipt = {
        'claim': 'Regression pins of the current program, equal to those of the engine program; '
        'the engine corpus is not changed',
        'engine_sha': (prefix / '.crysta-sha').read_text().strip(),
        'engine_cli_sha256': hashlib.sha256((prefix / 'bin/crysta').read_bytes()).hexdigest(),
        'corpus_expected_sha256': hashlib.sha256(expected_bytes).hexdigest(),
        'records': {},
    }
    with tempfile.TemporaryDirectory(
        prefix='selector-records-', dir=os.environ.get('TMPDIR')
    ) as work:
        for selected in ('ladder', 'fast_descent', 'fast_descent_and_ladder'):
            project = Path(work) / selected
            shutil.copytree(source / 'project', project)
            analysis = project / 'analysis/analysis.edi'
            text = re.sub(r'(?m)^_minimizer\.descent[^\n]*\n?', '', analysis.read_text())
            text += '\n_minimizer.chi_square_tolerance 1e-6\n'
            analysis.write_text(text + '_minimizer.descent ' + selected + '\n')
            args = ['fit', str(project), '--dry', '--verbosity', 'compact']
            edi = subprocess.run(
                [sys.executable, '-m', 'edi', *args, '--report', 'machine'],
                cwd=ROOT,
                text=True,
                capture_output=True,
                check=True,
            )
            assert output_about(edi.stderr, '_calculator.type') == calculator_load_warning(
                project
            ), 'The capture permits only the declared unsupported-calculator warning'
            lines = edi.stdout.splitlines()
            assert sum(line.startswith('elapsed_ms=') for line in lines) == 1, (
                'The real CLI capture must contain exactly one wall-time row'
            )
            kept = without_pair_count(edi.stdout).splitlines(keepends=True)
            current = ''.join(line for line in kept if not line.startswith('elapsed_ms='))
            receipt['records'][selected] = receipt_row(
                current, expected, engine_fields(prefix, args), selected
            )
    (HERE / 'selector-current.json').write_text(json.dumps(receipt, indent=2) + '\n')


if __name__ == '__main__':
    main()
