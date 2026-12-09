"""Resolve the bank identities used by frozen inputs through grouped example files."""

from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
CLI = Path('docs/user/cli')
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
    'sc-neut-tof_taurine-senju': 'senju.edi',
}


def packed_experiment(project, *, root=ROOT):
    if project.name == 'project' and project.parent.parent == root / CLI:
        filename = PACKED_FILES.get(project.parent.name)
        if filename is not None:
            return project / 'experiments' / filename
    return None


def unpack(data):
    """Split at the joining newlines while retaining the original bank bytes."""
    first, *following = data.split(b'\ndata_')
    blocks = [first, *(b'data_' + block for block in following)]
    names = [block.partition(b'\n')[0] for block in blocks]
    assert all(name.startswith(b'data_') and name[5:] for name in names), (
        'Each grouped example bank starts with its named data block'
    )
    assert len(set(names)) == len(names), 'Grouped example bank IDs are unique'
    return {name[5:].decode(): block for name, block in zip(names, blocks, strict=True)}


def read_source(path, *, root=ROOT):
    if path.suffix == '.edi' and path.parent.name == 'experiments':
        packed = packed_experiment(path.parent.parent, root=root)
        if packed is not None and path != packed and (root == ROOT or packed.is_file()):
            return unpack(packed.read_bytes())[path.stem]
    return path.read_bytes()


def source_files(project, *, root=ROOT):
    """Enumerate the bank paths that the frozen byte manifests use."""
    packed = packed_experiment(project, root=root)
    if packed is not None:
        yield from (packed.parent / f'{name}.edi' for name in unpack(packed.read_bytes()))
    yield from (path for path in project.rglob('*') if path.is_file() and path != packed)
