"""Resolve the bank identities used by frozen inputs through grouped example files."""

import re
from pathlib import Path

from tests.fixtures.metadata_transition import example_starts, fast_descent_pins
from tools.testing.project_fixtures import CLI_DIR as CLI
from tools.testing.project_fixtures import FIXTURES

ROOT = Path(__file__).resolve().parents[2]
PACKED_FILES = {
    'pd-neut-tof_ferrite-austenite-beer': 'beer.edi',
    'pd-neut-tof_ferrite-austenite-beer_joint': 'beer.edi',
    'pd-neut-tof_ho2bacuo5-wish': 'wish.edi',
    'pd-neut-tof_ncaf-wish': 'wish.edi',
    'pd-neut-tof_ncaf-wish-2bank_start-3': 'wish.edi',
    'pd-neut-tof_ncaf-wish-3bank_start-5': 'wish.edi',
    'pd-neut-tof_ncaf-wish-5bank_scan-6p': 'wish.edi',
    'pd-neut-tof_ncaf-wish-5bank_start-5': 'wish.edi',
    'pd-neut-tof_ncaf-wish-5bank_start-fullprof': 'wish.edi',
    'pd-neut-tof_ncaf-wish-5bank_synthetic-100p': 'wish.edi',
    'pd-neut-tof_y2cugamn4o12-wish_scan-32p': 'wish.edi',
    'sc-neut-tof_taurine-senju': 'senju.edi',
}
DATASET_ID = re.compile(rb'^[ \t]*_edi\.dataset_id(?=\s|$)', re.IGNORECASE)


def packed_experiment(project, *, root=ROOT):
    if project.name == 'project' and project.parent.parent in {root / CLI, root / FIXTURES}:
        filename = PACKED_FILES.get(project.parent.name)
        if filename is not None:
            return project / 'experiments' / filename
    return None


def historical_pin_bytes(path, data):
    """Check the added source provenance before authenticating the archived pin bytes."""
    path = Path(path)
    data = example_starts.previous_bytes(path, data)
    data = fast_descent_pins.previous_bytes(path, data)
    filename = PACKED_FILES.get(path.parent.name)
    if path.parent.parent != CLI or path.name != 'expected.json' or filename is None:
        return data
    # The five-bank start-5 witness predates the provenance field used by the CLI pin documents.
    if path.parent.name == 'pd-neut-tof_ncaf-wish-5bank_start-5':
        return data
    previous = b'    "provenance": "PROVENANCE.md"'
    current = previous + f',\n    "bank_blocks": "project/experiments/{filename}"'.encode()
    assert data.count(current) == 1, 'The live pin must declare its exact grouped bank source once'
    return data.replace(current, previous)


def unpack(data):
    """Split at the joining newlines while retaining each complete bank."""
    first, *following = data.split(b'\ndata_')
    blocks = [first, *(b'data_' + block for block in following)]
    names = [block.partition(b'\n')[0] for block in blocks]
    assert all(name.startswith(b'data_') and name[5:] for name in names), (
        'Each grouped example bank starts with its named data block'
    )
    assert len(set(names)) == len(names), 'Grouped example bank IDs are unique'
    return {name[5:].decode(): block for name, block in zip(names, blocks, strict=True)}


def dataset_declaration(dataset):
    return b'_edi.dataset_id ' + dataset.encode() + b'\n'


def historical_bank_bytes(block, dataset):
    """Verify the declared owner before comparing with a pre-membership bank pin."""
    declaration = dataset_declaration(dataset)
    lines = block.splitlines(keepends=True)
    records = [line for line in lines if DATASET_ID.match(line)]
    assert records == [declaration], (
        f'Each packed bank must declare dataset {dataset!r} exactly once'
    )
    return b''.join(line for line in lines if line != declaration)


def patterns(project):
    """List each physical pattern while retaining the legacy unbanked block shape."""
    return [
        bank
        for experiment in project.experiments
        for dataset in getattr(experiment, 'datasets', (experiment,))
        for bank in getattr(dataset, 'banks', (dataset,))
    ]


def read_source(path, *, root=ROOT):
    if path.suffix == '.edi' and path.parent.name == 'experiments':
        packed = packed_experiment(path.parent.parent, root=root)
        if packed is not None and path != packed and (root == ROOT or packed.is_file()):
            return historical_bank_bytes(unpack(packed.read_bytes())[path.stem], packed.stem)
    return path.read_bytes()


def source_files(project, *, root=ROOT):
    """Enumerate the bank paths that the frozen byte manifests use."""
    packed = packed_experiment(project, root=root)
    if packed is not None:
        for name in unpack(packed.read_bytes()):
            bank = packed.parent / f'{name}.edi'
            assert not bank.exists(), 'A grouped bank must not shadow a separate input file'
            yield bank
    yield from (path for path in project.rglob('*') if path.is_file() and path != packed)
