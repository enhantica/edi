"""Preserve App source oracles across the committed Ho2BaCuO5 fit starts."""

import functools
import json
from pathlib import Path

from tests.fixtures import experiment_blocks
from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.metadata_transition.schema_six_inputs import git, reverse_spans
from tests.fixtures.path_keys import repository_key

RECEIPT = Path(__file__).with_suffix('.json')
PROJECT = Path('docs/user/cli/pd-neut-tof_ho2bacuo5-wish/project')
BEFORE = '52d512739b0e1316bee943d2ad43be30ccd493df'
AFTER = 'a8c4b62a5'


@functools.cache
def rows():
    return json.loads(RECEIPT.read_text())['files']


def previous_wish_start(name, data):
    row = rows().get(repository_key(name))
    return restore(data, row) if row is not None else data


def generate():
    before, after = (git('rev-parse', rev).decode().strip() for rev in (BEFORE, AFTER))
    endpoints = (before, after)
    files = {}
    for member in ('analysis/analysis.edi', 'structures/Ho2O3.edi'):
        name = (PROJECT / member).as_posix()
        files[name] = reverse_spans(*(git('show', f'{rev}:{name}') for rev in endpoints))
    packed = PROJECT / 'experiments/wish.edi'
    old, new = (experiment_blocks.unpack(git('show', f'{rev}:{packed}')) for rev in endpoints)
    assert old.keys() == new.keys(), 'The changed WISH start retains every historical bank'
    for bank in sorted(old):
        name = packed.with_name(bank + '.edi').as_posix()
        files[name] = reverse_spans(
            experiment_blocks.historical_bank_bytes(old[bank], packed.stem),
            experiment_blocks.historical_bank_bytes(new[bank], packed.stem),
        )
    RECEIPT.write_text(json.dumps({'commits': list(endpoints), 'files': files}, indent=2) + '\n')


if __name__ == '__main__':
    generate()
