"""Check the paired times of a scan's fit in the released and in the current app."""

import json
import math
import statistics
import subprocess
import sys
import tempfile
from pathlib import Path

CONTRACT = json.loads(Path(__file__).with_name('interface.json').read_text())
RELEASE = CONTRACT['release']
SCENARIO = CONTRACT['scenario']
# The owner's limits, written here too so that an edit of the contract alone cannot move them.
BOUND = 1.05
PAIRS = 3
MOST_PAIRS = 20
SPREAD = 0.03


def fit_seconds(run):
    """The fit's time in one run's record."""
    return float(run['timings_tsv'].splitlines()[0].split('\t')[2]) / 1000


def quiet(pairs):
    """Whether the last three pairs are quiet: neither app's own times spread over the limit.

    Only the spread decides, never which app was faster, and the first three quiet pairs are the
    ones compared.
    """
    last = pairs[-PAIRS:]
    if len(last) < PAIRS:
        return False
    for name in ('baseline', 'candidate'):
        times = [fit_seconds(pair[name]) for pair in last]
        if (max(times) - min(times)) / statistics.median(times) > SPREAD:
            return False
    return True


def measurement(run, count=162):
    receipt = run['receipt']
    assert all(len(receipt[k]) == 64 for k in ('binary_sha256', 'timing_sha256')), (
        'The executed app and the code that times it must have their digests'
    )
    assert run['command'] == ['--demo', '--demo-only', SCENARIO], (
        'Timing must run the whole adaptive scan with its chart shown'
    )
    assert run['returncode'] == 0, 'The app must report all files fitted'
    assert len(run['files']) == count and len(set(run['files'])) == count, (
        'The timing subject must retain the independently counted 162-file input'
    )
    rows = [line.split('\t') for line in run['timings_tsv'].splitlines()]
    assert [row[:2] for row in rows] == [[SCENARIO, 'fit']] and len(rows[0]) == 3, (
        'The app must record exactly one time, that of the fit'
    )
    milliseconds = float(rows[0][2])
    assert math.isfinite(milliseconds) and milliseconds > 0, (
        'The recorded time must be finite and positive'
    )
    start, finish = run['process_started_ns'], run['process_finished_ns']
    assert type(start) is int and type(finish) is int and 0 <= start < finish, (
        'Caller monotonic process boundaries must establish actual back-to-back execution'
    )
    assert milliseconds * 1000000 <= finish - start, (
        'The fit must lie inside the independently observed process lifetime'
    )
    return milliseconds / 1000


def paired(document, expected_context):
    assert document['schema'] == 2, 'Paired timing evidence must use the declared schema'
    assert document['context'] == expected_context, (
        'A timing verdict must bind the current CI run, attempt and source head'
    )
    runs = document['pairs']
    # Before: three pairs, and a noisy one was red at once. After: pairs are added until three in a
    # row are quiet, at most twenty. The record keeps them all.
    assert PAIRS <= len(runs) <= MOST_PAIRS, (
        'The performance verdict requires three to twenty fresh back-to-back pairs'
    )
    baseline, candidate = [], []
    for index, pair in enumerate(runs):
        expected_order = ['baseline', 'candidate'] if index % 2 == 0 else ['candidate', 'baseline']
        assert pair['order'] == expected_order, 'Pair order must alternate to expose host drift'
        left, right = pair['baseline'], pair['candidate']
        assert left['host'] == right['host'] == document['host'], (
            'Both apps in every pair must run on the same actual host'
        )
        assert left['environment'] == right['environment'] == document['environment'], (
            'Paired apps must have identical worker settings and runtime environment'
        )
        assert left['input_sha256'] == right['input_sha256'] == document['input_sha256'], (
            'Paired apps must fit identical input bytes, not their different example copies'
        )
        assert left['files'] == right['files'] == document['files'], (
            'Every pair must fit the same independently enumerated file list'
        )
        assert left['receipt']['release'] == RELEASE, (
            'The reference must be the published app of the release interface.json names'
        )
        assert right['receipt']['edi_commit'] == expected_context['head'], (
            'The measured candidate must be compiled from the current source head'
        )
        assert left['receipt']['timing_sha256'] == right['receipt']['timing_sha256'], (
            'Both apps must use identical timing instrumentation'
        )
        assert left['receipt']['binary_sha256'] != right['receipt']['binary_sha256'], (
            'A reference binary must not be reused as the candidate measurement'
        )
        first, second = (pair[name] for name in expected_order)
        assert first['process_finished_ns'] < second['process_started_ns'], (
            'A back-to-back pair must never run its apps concurrently'
        )
        b, c = measurement(left), measurement(right)
        baseline.append(b)
        candidate.append(c)
    assert not any(quiet(runs[:count]) for count in range(PAIRS, len(runs))), (
        'No pair is measured after the first three quiet ones, so that none can be chosen'
    )
    assert quiet(runs), 'Noisy paired timing is inconclusive and cannot produce a green 5% verdict'
    baseline, candidate = baseline[-PAIRS:], candidate[-PAIRS:]
    # Reuse the shared comparison algorithm after proving completeness.
    with tempfile.TemporaryDirectory() as directory:
        path = Path(directory) / 'total.tsv'
        path.write_text(
            ''.join(
                f'{name}\tfit\t{seconds}\n'
                for name, values in (('base', baseline), ('fixed', candidate))
                for seconds in values
            )
        )
        result = subprocess.run(
            [sys.executable, str(Path(__file__).with_name('compare.py')), str(path), str(BOUND)],
            capture_output=True,
            text=True,
            check=False,
        )
    assert result.returncode == 0, (
        'The 162-file adaptive scan must take at most 5% longer than in the last release: '
        + result.stdout
    )
    return statistics.median(candidate) / statistics.median(baseline)
