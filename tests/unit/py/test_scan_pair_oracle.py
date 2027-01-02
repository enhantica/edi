"""The comparison of scan times accepts complete matching pairs only, up to its limit."""

import copy
import json

import pytest

from tests.fixtures.scan_pair import measure
from tests.fixtures.scan_pair.oracle import RELEASE, SCENARIO, paired

CONTEXT = {'head': 'c' * 40, 'run_id': '123', 'attempt': '1'}


def sample_run(name, start, seconds):
    files = [f'{index}.dat' for index in range(162)]
    receipt = {
        'release': RELEASE if name == 'baseline' else '',
        'binary_sha256': ('a' if name == 'baseline' else 'b') * 64,
        'timing_sha256': 'd' * 64,
        'edi_commit': 'f' * 40 if name == 'baseline' else CONTEXT['head'],
    }
    return {
        'receipt': receipt,
        'files': files,
        'host': {'node': 'same-host'},
        'environment': {'OMP_NUM_THREADS': '1'},
        'input_sha256': 'e' * 64,
        'process_started_ns': start,
        'process_finished_ns': start + int((seconds + 0.1) * 1e9),
        'command': ['--demo', '--demo-only', SCENARIO],
        'returncode': 0,
        'timings_tsv': f'{SCENARIO}\tfit\t{seconds * 1000}\n',
    }


def document(ratio=1.04, seconds=((1, None),) * 3):
    """Pairs with these times of the released and the current app, or with one ratio."""
    pairs = []
    for index, (base, current) in enumerate(seconds):
        times = {'baseline': base, 'candidate': base * ratio if current is None else current}
        order = ['baseline', 'candidate'] if index % 2 == 0 else ['candidate', 'baseline']
        pair = {'order': order}
        start = (index + 1) * 10000000000
        for name in order:
            pair[name] = sample_run(name, start, times[name])
            start = pair[name]['process_finished_ns'] + 1
        pairs.append(pair)
    return {
        'schema': 2,
        'context': CONTEXT,
        'host': {'node': 'same-host'},
        'environment': {'OMP_NUM_THREADS': '1'},
        'input_sha256': 'e' * 64,
        'files': pairs[0]['baseline']['files'],
        'pairs': pairs,
    }


@pytest.mark.parametrize('ratio', [1.0, 1.05])
def test_paired_scan_bound_accepts_only_complete_matching_evidence_at_the_boundary(ratio):
    assert paired(document(ratio), CONTEXT) == pytest.approx(ratio), (
        'The independent paired comparator must retain the inclusive unchanged 1.05 boundary'
    )


@pytest.mark.parametrize(
    'escape',
    [
        'slower',
        'wrong-baseline',
        'wrong-head',
        'wrong-run',
        'wrong-host',
        'wrong-input',
        'missing-pair',
        'missing-file',
        'second-interval',
        'refused-work',
        'empty-evidence',
        'nonfinite',
        'concurrent',
        'unbound-clock',
        'different-observer',
        'noisy',
        'wrong-command',
    ],
)
def test_paired_scan_oracle_refuses_each_ordinary_measurement_escape(escape):
    value = copy.deepcopy(document())
    pair = value['pairs'][0]
    candidate = pair['candidate']
    if escape == 'slower':
        value = document(1.050001)
    elif escape == 'wrong-baseline':
        pair['baseline']['receipt']['release'] = '26.20'
    elif escape == 'wrong-head':
        candidate['receipt']['edi_commit'] = 'a' * 40
    elif escape == 'wrong-run':
        value['context'] = dict(CONTEXT, run_id='122')
    elif escape == 'missing-pair':
        value['pairs'].pop()
    else:
        mutate_candidate(candidate, pair['baseline'], escape)
    with pytest.raises(AssertionError):
        paired(value, CONTEXT)


def mutate_candidate(candidate, baseline, escape):
    if escape == 'wrong-host':
        candidate['host'] = {'node': 'other-host'}
    elif escape == 'wrong-input':
        candidate['input_sha256'] = 'f' * 64
    elif escape == 'missing-file':
        candidate['files'] = candidate['files'][:-1]
    elif escape == 'second-interval':
        candidate['timings_tsv'] += f'{SCENARIO}\treset\t10\n'
    elif escape == 'refused-work':
        candidate['returncode'] = 1
    elif escape == 'empty-evidence':
        candidate['timings_tsv'] = ''
    elif escape == 'nonfinite':
        candidate['timings_tsv'] = f'{SCENARIO}\tfit\tnan\n'
    elif escape == 'concurrent':
        candidate['process_started_ns'] = baseline['process_started_ns']
    elif escape == 'unbound-clock':
        candidate['process_finished_ns'] = candidate['process_started_ns'] + 1
    elif escape == 'different-observer':
        candidate['receipt']['timing_sha256'] = 'f' * 64
    elif escape == 'noisy':
        candidate['timings_tsv'] = f'{SCENARIO}\tfit\t1080\n'
    else:
        candidate['command'] = ['--demo', '--demo-only', 'perf-control-partial']


# The fit times of the night of 2 January: the released app alone spread by 7 %.
MILLISECONDS = ((3269, 3157), (3142, 3121), (3047, 3115))
NOISY = tuple((base / 1000, current / 1000) for base, current in MILLISECONDS)


def test_noisy_pairs_are_measured_again_and_the_first_quiet_ones_compared():
    later = ((3.2, 3.15), (3.22, 3.16), (3.19, 3.17), (3.2, 3.16))
    found = paired(document(seconds=NOISY + later[:3]), CONTEXT)
    assert found == pytest.approx(3.16 / 3.2), (
        'The fourth, fifth and sixth pair are the first three quiet ones in a row'
    )
    with pytest.raises(AssertionError, match='none can be chosen'):
        paired(document(seconds=NOISY + later), CONTEXT)


def test_quiet_pairs_after_noise_keep_the_limit_of_five_percent():
    slower = ((3.00, 3.18),) * 3
    with pytest.raises(AssertionError, match='at most 5% longer'):
        paired(document(seconds=((3.3, 3.0), (3.6, 3.0), *slower)), CONTEXT)


@pytest.mark.parametrize(
    ('count', 'message'), [(20, 'inconclusive'), (21, 'three to twenty')], ids=['all', 'too-many']
)
def test_pairs_that_never_get_quiet_are_refused(count, message):
    noise = tuple((3.0 + 0.3 * (index % 2), 3.0) for index in range(count))
    with pytest.raises(AssertionError, match=message):
        paired(document(seconds=noise), CONTEXT)


@pytest.mark.parametrize(
    ('times', 'late', 'count'),
    [
        (((3.0, 3.0),) * 20, False, 3),
        ((*NOISY, (3.2, 3.15), (3.22, 3.16), (3.19, 3.17), (3.2, 3.16)), False, 6),
        (((3.0, 3.0), (3.3, 3.0)) * 15, False, 20),
        (((3.0, 3.0), (3.3, 3.0)) * 15, True, 0),
    ],
    ids=['quiet-at-once', 'quiet-later', 'never-quiet', 'out-of-time'],
)
def test_the_measurement_stops_at_the_first_quiet_pairs(tmp_path, monkeypatch, times, late, count):
    def cycle(*arguments):
        destination = arguments[3]
        kind, _, rest = destination.name.partition('-')
        if kind == 'warmup':
            return {}
        index, name = rest.split('-')
        return sample_run(name, 0, times[int(index)][name == 'candidate'])

    monkeypatch.setattr(measure, 'cycle', cycle)
    monkeypatch.setattr(measure, 'released', lambda folder: (folder, {}))
    monkeypatch.setattr(measure, 'built', lambda binary: (binary, {}))
    monkeypatch.setattr(measure, 'LATEST_PAIR_SECONDS', -1 if late else 720)
    monkeypatch.delenv('EDI_DEMO_DELAY_MS', raising=False)
    output = tmp_path / 'scan.json'
    measure.measure('released', 'current', output, tmp_path)
    pairs = json.loads(output.read_text())['pairs']
    assert len(pairs) == count, 'Pairs are added only until three in a row are quiet'
    assert [pair['order'][0] for pair in pairs] == [
        ('baseline', 'candidate')[index % 2] for index in range(count)
    ], 'Every added pair starts with the other app'
