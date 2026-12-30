"""Preserve pre-retake byte witnesses for the two shifted fit examples."""

import functools
import hashlib
import json
from pathlib import Path

from tests.fixtures.metadata_transition import example_constraints
from tests.fixtures.metadata_transition.microstructure_inputs import restore
from tests.fixtures.path_keys import repository_key

RECEIPT = Path(__file__).with_suffix('.json')
REVISION = 'd6c74befe9bc8ba40a04792eb1fbab23d4b19e4e'
NICKEL = 'pd-neut-cwl_ho2banio5-d1b'
COPPER = 'pd-neut-tof_ho2bacuo5-wish'


@functools.cache
def receipt():
    return json.loads(RECEIPT.read_text())


def rows():
    return receipt()['files']


def project_hashes(project, *, historical=False):
    hashes = {}
    for path in sorted(project.rglob('*')):
        if path.is_file():
            data = path.read_bytes()
            if historical:
                data = example_constraints.previous_content(data)
            hashes[path.relative_to(project).as_posix()] = hashlib.sha256(data).hexdigest()
    return hashes


def previous_bytes(name, data):
    data = example_constraints.previous_content(data)
    row = rows().get(repository_key(name))
    if row is not None and hashlib.sha256(data).hexdigest() == row['after_sha256']:
        return restore(data, row)
    return data


@functools.cache
def by_content():
    return {row['after_sha256']: row for row in rows().values()}


def previous_content(data):
    data = example_constraints.previous_content(data)
    row = by_content().get(hashlib.sha256(data).hexdigest())
    return restore(data, row) if row is not None else data


def project_inventory(git, project, revision):
    members = git('ls-tree', '-r', '-z', '--name-only', revision, '--', project)
    return {
        name.removeprefix(project + '/'): hashlib.sha256(
            git('show', f'{revision}:{name}')
        ).hexdigest()
        for name in members.decode().strip('\0').split('\0')
    }


def generate():
    from tests.fixtures import experiment_blocks  # noqa: PLC0415
    from tests.fixtures.metadata_transition.schema_six_inputs import (  # noqa: PLC0415
        git,
        reverse_spans,
    )

    nickel, copper = (Path('docs/user/cli') / case for case in (NICKEL, COPPER))
    projects = {}
    for example in (nickel, copper):
        project = (example / 'project').as_posix()
        before = project_inventory(git, project, REVISION + '^')
        after = project_inventory(git, project, REVISION)
        assert before.keys() == after.keys(), 'The retake keeps the complete project inventory'
        projects['repo:' + project] = {'before': before, 'after': after}

    banks_file = copper / 'project/experiments/wish.edi'
    paths = (
        nickel / 'project/experiments/pattern.edi',
        banks_file,
        copper / 'project/analysis/analysis.edi',
        copper / 'project/structures/Ho2O3.edi',
        copper / 'expected.json',
    )
    files = {}
    for path in paths:
        before, after = (git('show', f'{rev}:{path}') for rev in (REVISION + '^', REVISION))
        assert before != after, 'Every retake receipt must represent a committed byte change'
        files[path.as_posix()] = reverse_spans(before, after)
        if path != banks_file:
            continue
        old, new = map(experiment_blocks.unpack, (before, after))
        assert old.keys() == new.keys(), 'The shifted input preserves all packed WISH bank names'
        for bank in old:
            name = path.with_name(bank + '.edi').as_posix()
            start, retake = (
                experiment_blocks.historical_bank_bytes(blocks[bank], path.stem)
                for blocks in (old, new)
            )
            files[name] = reverse_spans(start, retake)
    RECEIPT.write_text(
        json.dumps({'revision': REVISION, 'files': files, 'projects': projects}, indent=2) + '\n'
    )


if __name__ == '__main__':
    generate()
