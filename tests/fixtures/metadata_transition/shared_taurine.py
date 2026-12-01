"""Verify the exact taurine Shared conversion before consulting historical oracles."""

import functools
import hashlib
import json
import subprocess
from pathlib import Path

from tests.fixtures.path_keys import repository_key

ROOT = Path(__file__).resolve().parents[3]
PINS = Path(__file__).with_suffix('.json')
REVISION = '98959e55f2bac9a038866787213127fcbf2dcf94'
PROJECT = 'docs/user/cli/sc-neut-tof_taurine-senju/project/'
DIAGONALS = ('11', '22', '33')
ANALYSIS = PROJECT + 'analysis/analysis.edi'
FOLLOWERS = tuple(PROJECT + f'experiments/senju_{i}.edi' for i in range(2, 7))


def digest(data):
    return hashlib.sha256(data).hexdigest()


def restore(name, data):
    if name != ANALYSIS:
        for axis in DIAGONALS:
            line = f'_extinction.coefficient_{axis} 0'.encode()
            data = data.replace(line + b'()\n', line + b'\n', 1)
        return data
    path = 'senju_{}.extinction.coefficient_{}'
    shared = 'loop_\n_parametric_fit_shared.parameter_unique_name\n' + ''.join(
        path.format(1, axis) + '\n' for axis in DIAGONALS
    )
    old = 'loop_\n_alias.id\n_alias.parameter_unique_name\n' + ''.join(
        f'x{axis}_{i} ' + path.format(i, axis) + '\n' for i in range(1, 7) for axis in DIAGONALS
    )
    old += '\nloop_\n_constraint.id\n_constraint.expression\n' + ''.join(
        f'x{axis}_{i} "x{axis}_{i} = x{axis}_1"\n' for i in range(2, 7) for axis in DIAGONALS
    )
    return data.replace(shared.encode(), old.encode(), 1)


@functools.cache
def pins():
    return json.loads(PINS.read_text())['files']


def previous_bytes(name, data):
    name = repository_key(name)
    record = pins().get(name)
    if record is None or digest(data) == record['before']:
        return data
    assert digest(data) == record['after'], (
        'The Shared conversion is admitted only for the entire independently archived source'
    )
    before = restore(name, data)
    assert digest(before) == record['before'], (
        'The Shared conversion changes only the declared ties and their follower free markers'
    )
    return before


def reader_values(name, expected, source):
    if name not in FOLLOWERS or previous_bytes(name, source) == source:
        return expected
    result = dict(expected)
    for axis in DIAGONALS:
        key = '_extinction_coefficient_' + axis
        assert result[key] == ['0'], 'The archived taurine follower coefficient was fixed at zero'
        result[key] = ['0()']
    return result


def generate():
    files = {}
    for name in (ANALYSIS, *FOLLOWERS):
        before, after = (
            subprocess.check_output(['git', 'show', rev + ':' + name], cwd=ROOT)
            for rev in (REVISION + '^', REVISION)
        )
        assert before != after and restore(name, after) == before, (
            'Every taurine source pin is bound to the exact owner-authorized conversion'
        )
        files[name] = {'before': digest(before), 'after': digest(after)}
    PINS.write_text(json.dumps({'revision': REVISION, 'files': files}, indent=2) + '\n')


if __name__ == '__main__':
    generate()
