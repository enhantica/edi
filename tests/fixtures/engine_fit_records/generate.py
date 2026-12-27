"""Capture pinned-engine parity records after checking unchanged external references."""

import argparse
import hashlib
import json
import subprocess
from pathlib import Path

from tests.conftest import corpus_case_dir, crysta_reference_prefix

HERE = Path(__file__).resolve().parent


def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def fields(text):
    return dict(line.split('=', 1) for line in text.splitlines())


def capture(case, verbosity):
    source = corpus_case_dir(case)
    cli = crysta_reference_prefix() / 'bin/crysta'
    command = [str(cli), 'fit', str(source / 'project'), '--dry', '--verbosity', verbosity]
    run = subprocess.run(command, text=True, capture_output=True, check=True, timeout=30)
    if run.stderr:
        raise ValueError(run.stderr)
    record = (
        '\n'.join(
            line
            for line in run.stdout.splitlines()
            if not line.startswith('elapsed_ms=') and '.elapsed_ms=' not in line
        )
        + '\n'
    )
    return (
        source,
        record,
        {
            'claim': 'Pinned crysta CLI parity regression pin, not an independent physics oracle',
            'engine_sha': (crysta_reference_prefix() / '.crysta-sha').read_text().strip(),
            'cli_sha256': digest(cli),
            'invocation': ['fit', f'tests/fitting/{case}/project', *command[3:]],
            'input_sha256': {
                p.relative_to(source / 'project').as_posix(): digest(p)
                for p in sorted((source / 'project').rglob('*'))
                if p.is_file()
            },
        },
    )


def capture_cosio_default():
    _, record, provenance = capture('cosio-d20-s1', 'compact')
    if fields(record)['status'] != 'done' or fields(record)['converged'] != 'true':
        raise ValueError('The fit of the CoSiO project reaches its minimum')
    provenance['decision'] = 'A step beyond a limit is taken up to the limit, so the fit goes on'
    (HERE / 'cosio-default.json').write_text(
        json.dumps({'provenance': provenance, 'record': record}, indent=2) + '\n'
    )


def checked(source, actual):
    """Check the record against every FullProf value of the corpus, at its own bound."""
    reference = json.loads((source / 'expected.json').read_text())['variants']['ladder'][
        'quantities'
    ]
    checks = {}
    for name, spec in reference.items():
        if spec['kind'] != 'reference':
            continue
        value = float(actual[name])
        bound = max(spec['tol_abs'] or 0, (spec['tol_rel'] or 0) * abs(spec['value']))
        if abs(value - spec['value']) > bound:
            raise ValueError(f'Independent FullProf reference missed: {name}')
        checks[name] = {'actual': value, 'reference': spec['value'], 'bound': bound}
    return checks


def capture_joint_default():
    source, record, provenance = capture('ncaf-wish-3bank-s5', 'full')
    actual = fields(record)
    if actual['status'] != 'done' or actual['converged'] != 'true':
        raise ValueError('The joint fit reaches its minimum')
    if actual['descent'] != 'fast_descent':
        raise ValueError('The default way of descent is fast descent')
    provenance['decision'] = (
        'Fast descent is the default, so the fit stops elsewhere than the ladder'
    )
    provenance['independent_checks'] = checked(source, actual)
    (HERE / 'joint-fast-default.json').write_text(
        json.dumps({'provenance': provenance, 'record': record}, indent=2) + '\n'
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--two-probe-default', action='store_true')
    parser.add_argument('--canonical-default', action='store_true')
    parser.add_argument('--cosio-default', action='store_true')
    parser.add_argument('--joint-default', action='store_true')
    args = parser.parse_args()
    if args.cosio_default:
        capture_cosio_default()
        return
    if args.joint_default:
        capture_joint_default()
        return
    source, record, provenance = capture('ncaf-wish-3bank-s5', 'full')
    actual = fields(record)
    checks = checked(source, actual)
    baseline = source / 'goldens/joint-default.json'
    provenance.update({
        'decision': 'Out-of-range TOF reflections paint their finite tails',
        'historical_record_sha256': digest(baseline),
        'fullprof_expected_sha256': digest(source / 'expected.json'),
        'fullprof_files_sha256': {
            p.name: digest(p) for p in sorted((source / 'fullprof').iterdir()) if p.is_file()
        },
        'independent_checks': checks,
    })
    if args.canonical_default:
        previous = HERE / 'joint-two-probe-default.json'
        old = json.loads(previous.read_text())['record']
        if old.count('\ndescent=multistart_prune\n') != 1 or record != old.replace(
            '\ndescent=multistart_prune\n', '\ndescent=fast_descent_and_ladder\n'
        ):
            raise ValueError('Canonical naming must preserve every earlier two-probe record byte')
        provenance.update({
            'decision': 'Canonical default name; every mechanism and numerical row unchanged',
            'previous_name_record_sha256': digest(previous),
        })
        (HERE / 'joint-canonical-default.json').write_text(
            json.dumps({'provenance': provenance, 'record': record}, indent=2) + '\n'
        )
        return
    name = 'joint-two-probe-default.json' if args.two_probe_default else 'joint-tail-default.json'
    if args.two_probe_default:
        if actual['descent'] != 'multistart_prune' or actual['iterations'] != '4':
            raise ValueError(
                'The two-probe default receipt requires its four-iteration two-probe run'
            )
        provenance.update({
            'decision': 'Default probes fast descent and ladder; same minimum',
            'previous_policy_record_sha256': digest(HERE / 'joint-tail-default.json'),
            'previous_policy': 'Explicit ladder, seven iterations; complete record retained',
        })
    (HERE / name).write_text(
        json.dumps(
            {
                'provenance': provenance,
                'record': record,
            },
            indent=2,
        )
        + '\n'
    )


if __name__ == '__main__':
    main()
