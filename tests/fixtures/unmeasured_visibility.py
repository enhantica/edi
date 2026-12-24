"""Small fixed-scale powder projects with an independently fitted constant."""

import re
from pathlib import Path
from tempfile import TemporaryDirectory

import edi

from tests.fixtures.project_exports import powder


def samples(mode):
    start, step = (7000, 40) if mode == 'tof' else (18, 0.25)
    return [
        (start + step * i, 150 if i == 5 else 3 + i % 4, 0 if i == 5 else 1 + i % 2)
        for i in range(11)
    ]


def materialize(directory, mode, *, region=True, rows=None, overrides=None):
    rows = samples(mode) if rows is None else rows
    dead = rows[5][0]
    sections = (
        (
            'loop_\n_excluded_region.id\n_excluded_region.start\n_excluded_region.end\n'
            f'1 {dead} {dead}\n'
        )
        if region
        else ''
    )
    header = powder.experiment_text(
        mode, links='salt 0', sections=sections, background='1 0 1()', overrides=overrides
    ).split('_data.intensity_meas_su\n', 1)[0]
    return powder.write_project(
        directory,
        mode,
        experiment=(
            header + '_data.intensity_meas_su\n' + ''.join(f'{x} {y} {su}\n' for x, y, su in rows)
        ),
    )


def coincident_samples():
    rows = samples('neutron')
    x, _, _ = rows[3]
    rows.insert(4, (x, 900, 0))
    return rows


def later_samples():
    return [
        (x, 150 if i == 5 else y, 0 if i == 7 else (2 if i == 5 else su))
        for i, (x, y, su) in enumerate(samples('neutron'))
    ]


def materialize_scan(directory):
    root = materialize(directory, 'neutron')
    analysis = root / 'analysis'
    analysis.mkdir()
    (analysis / 'analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type sequential\n'
        '_sequential_fit.data_dir scan\n_sequential_fit.file_pattern *.xye\n'
        '_sequential_fit.template_file first.xye\n',
        encoding='ascii',
    )
    scan = root / 'scan'
    scan.mkdir()
    for name, rows in (
        ('first.xye', samples('neutron')),
        ('later.xye', later_samples()),
        ('replacement.xye', later_samples()),
    ):
        (scan / name).write_text(''.join(f'{x} {y} {su}\n' for x, y, su in rows), encoding='ascii')
    return root


def tof_edge_samples():
    rows = powder.observations('tof')
    dead = {rows[0][0], rows[1][0], rows[-1][0]}
    return [(x, y, 0 if x in dead else su) for x, y, su in rows]


def materialize_fullprof_edges(directory):
    rows = tof_edge_samples()
    text = powder.experiment_text('tof')
    header = text.split('_data.intensity_meas_su\n', 1)[0] + '_data.intensity_meas_su\n'
    native = powder.write_project(
        directory.with_name('before-fullprof'),
        'tof',
        experiment=header + ''.join(f'{x} {y} {su}\n' for x, y, su in rows),
    )
    project = edi.Project.load(native)
    exported = project.export('FullProf', directory.with_name('fullprof'), fixed=True)
    edi.Project.load(exported).save_as(directory)
    metadata = directory / 'project.edi'
    text = re.sub(
        r'(?m)^(_metadata\.(?:created|last_modified))[^\n]*',
        r'\1 ?',
        metadata.read_text(encoding='ascii'),
    )
    metadata.write_text(text, encoding='ascii')
    return directory


def project_files(case_id):
    if case_id not in {
        'neutron',
        'tof',
        'authored-singleton',
        'fullprof-edges',
        'coincident-channels',
    }:
        return {}
    with TemporaryDirectory() as scratch:
        directory = Path(scratch) / case_id
        if case_id == 'authored-singleton':
            root = materialize_scan(directory)
        elif case_id == 'fullprof-edges':
            root = materialize_fullprof_edges(directory)
        elif case_id == 'coincident-channels':
            root = materialize(directory, 'neutron', rows=coincident_samples(), region=False)
        else:
            root = materialize(directory, case_id)
        return {
            file.relative_to(root).as_posix(): file.read_bytes()
            for file in root.rglob('*')
            if file.is_file()
        }
