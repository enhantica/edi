"""Behind Create experiment nothing of the whole app changes until Create is pressed."""

import json
import shutil

import pytest

from tests.fixtures.gsas_measured.patterns import GEOMETRY, MANTID, MULTIPLIED, write_pattern
from tests.fixtures.lab_measured.files import xrdml
from tests.integration.app.online_load_host import ROOT, run_online_host
from tests.integration.app.test_load_file_families import prepare_inputs

# RALF counts in 1/32 us: three bins of 20 us from 20000 us on, near 2.8 A for a DIFC of 7000.
LATE = 'BANK 3 3 3 RALF 640000 640 640000 0.00100 FXYE\n20010 160 10\n20030 220 15\n20050 140 5\n'
OTHER = LATE.replace('BANK 3', 'BANK 7')
MADE_UP = 'Synthetic powder\n' + MANTID + MULTIPLIED


def instrument_files(files):
    tof = (ROOT / 'tests/fixtures/sample_broadening/tof.instprm').read_text(encoding='utf-8')
    for old, new in (
        ('difC:16000.0', 'difC:7476.91'),
        ('difA:0.0', 'difA:-1.54'),
        ('Zero:0.0', 'Zero:-9.19'),
    ):
        assert old in tof, f'The instrument file states {old} before it is changed'
        tof = tof.replace(old, new)
    write_pattern(files, 'conversion.instprm', tof)
    # ICONS gives 1.540500, 1.544300 and, as the last number, the ratio 0.500000.
    shutil.copyfile(
        ROOT / 'tests/fixtures/legacy_powder_projects/gsas/lab.prm', files / 'tube.prm'
    )
    # Three banks: ICONS gives 48235.19, 34622.11 and 13019.87 us/A.
    shutil.copyfile(
        ROOT / 'tests/fixtures/instrument_resolution/isishrpd.prm', files / 'three-banks.prm'
    )
    for loss in ('deleted', 'damaged'):
        shutil.copyfile(files / 'beam.prm', files / f'instrument-{loss}.prm')
        shutil.copyfile(files / 'values.xye', files / f'data-{loss}.xye')


def data_files(files):
    write_pattern(files, 'late.gsa', MADE_UP + LATE)
    # The comment states tth 76.25deg and DIFC 4321.125, no offset and no quadratic term.
    write_pattern(files, 'stated.gsa', MADE_UP + GEOMETRY + LATE)
    write_pattern(files, 'banks.gsa', MADE_UP + LATE + OTHER)
    others = MADE_UP + LATE.replace('BANK 3', 'BANK 4') + LATE.replace('BANK 3', 'BANK 8')
    write_pattern(files, 'other-banks.gsa', others)
    # build_nexus.py writes difc 74769.1 us/nm, difa -1.54, tzero -9.29 and polar_angle 144.845.
    shutil.copyfile(ROOT / 'tests/fixtures/online_links/tof_bank.h5', files / 'tof_bank.h5')
    # The uncertainties differ: one value in every row says that nobody measured them (ADR-0126).
    rows = (
        (20 + 0.1 * i, 1000 + (400 if i % 50 == 25 else i % 7 - 2), 30 + i % 3) for i in range(201)
    )
    write_pattern(files, 'earlier.xye', '40 601 1\n44 602 1\n48 603 1\n52 604 1\n')
    write_pattern(files, 'pattern.xye', ''.join(f'{x:g} {y} {su}\n' for x, y, su in rows))


def folder_of_patterns(mailbox, name, count, first=21.5):
    """Patterns of three points; from 1.5 degrees on, offset.prm moves them below zero."""
    folder = mailbox / name
    folder.mkdir()
    for index in range(count):
        points = zip((first, first + 1.25, first + 2.625), (70, 80, 90), strict=True)
        write_pattern(
            folder, f'added-{index}.xye', ''.join(f'{x:g} {y + index} 1\n' for x, y in points)
        )
    return {
        'folder': folder.as_uri(),
        'files': [file.as_uri() for file in sorted(folder.iterdir())],
    }


def lab_files(mailbox):
    """Two patterns of two tubes, each stating its own lines: as two files and as one."""
    scan = {'start': 21.5, 'end': 24.5, 'values': [70, 80, 90, 85]}
    tubes = [
        {'scans': [scan], 'alpha1': alpha1, 'alpha2': alpha2}
        for alpha1, alpha2 in ((1.5406, 1.5444), (1.5412, 1.5461))
    ]
    chosen = {}
    for name, files in (('two-files', [tubes[:1], tubes[1:]]), ('one-file', [tubes])):
        folder = mailbox / name
        folder.mkdir()
        paths = [folder / f'lab-{index}.xrdml' for index in range(len(files))]
        for path, measurements in zip(paths, files, strict=True):
            path.write_bytes(xrdml(measurements))
        chosen[name] = {'folder': folder.as_uri(), 'files': [path.as_uri() for path in paths]}
    return chosen


def linked_projects(mailbox):
    """One project per case, whose bank reads the four counts of the file beside it."""
    projects = {}
    for case in ('default', 'explicit', 'earlier-link'):
        root = mailbox / f'linked-{case}'
        shutil.copytree(ROOT / 'tests/fixtures/loop_parameter_ids/line-segment', root / 'project')
        bank = root / 'project/experiments/bank.edi'
        text = bank.read_text(encoding='utf-8')
        bank.write_text(
            text[: text.index('\nloop_\n_data.two_theta')]
            + '\n_data_source.file_name original.xye\n_data_source.path ../original.xye\n',
            encoding='utf-8',
        )
        write_pattern(root, 'original.xye', '40 501 1\n44 502 1\n48 503 1\n52 504 1\n')
        projects[case] = (root / 'project').as_uri()
    return projects


def collect_inputs(mailbox, address=None):
    """Write every file the cases choose, and the list of them the Qt host reads."""
    inputs = prepare_inputs(mailbox)
    files = mailbox / 'inputs'
    instrument_files(files)
    data_files(files)
    (files / 'second-phase.cif').write_text(
        'data_second-phase\n_cell_length_a 5.1\n_cell_length_b 5.1\n_cell_length_c 5.1\n'
        '_cell_angle_alpha 90\n_cell_angle_beta 90\n_cell_angle_gamma 90\n'
        '_space_group_name_H-M_alt "P 1"\nloop_\n_atom_site_label\n_atom_site_type_symbol\n'
        '_atom_site_fract_x\n_atom_site_fract_y\n_atom_site_fract_z\nSi Si 0 0 0\n',
        encoding='ascii',
    )
    inputs['paths'] = {file.name: file.as_uri() for file in files.iterdir()}
    inputs['address'] = address
    inputs['linked'] = linked_projects(mailbox)
    inputs['selections'] |= {
        'three': folder_of_patterns(mailbox, 'three-files', 3),
        'grown': folder_of_patterns(mailbox, 'grown-scan', 2),
        'deleted': folder_of_patterns(mailbox, 'deleted-scan', 2),
        'damaged': folder_of_patterns(mailbox, 'damaged-scan', 2),
        'shifted': folder_of_patterns(mailbox, 'shifted-scan', 2, first=1.5),
        'becomes': folder_of_patterns(mailbox, 'becomes-scan', 2),
        'partly': folder_of_patterns(mailbox, 'partly-read', 2),
    }
    inputs['selections'] |= lab_files(mailbox)
    (mailbox / 'no-data').mkdir()
    inputs['selections']['none'] = {'folder': (mailbox / 'no-data').as_uri(), 'files': []}
    for name in ('empty.xye', 'log.xye'):
        write_pattern(mailbox / 'partly-read', name, 'written by hand\n')
    (mailbox / 'load-files.json').write_text(json.dumps(inputs), encoding='utf-8')


@pytest.fixture(scope='module')
def collect_host(tmp_path_factory):
    mailbox = tmp_path_factory.mktemp('create-collects')
    collect_inputs(mailbox)
    with run_online_host(
        mailbox,
        session_type='CreateCollectsSession',
        failure_entries=False,
        request_timeout=90,
        hover_enabled=True,
    ) as host:
        host.check('ground')
        yield host


@pytest.mark.parametrize(
    'case',
    [
        'cwl-cancel-first',
        'cwl-create-second',
    ],
)
def test_only_create_changes_the_project(collect_host, case):
    collect_host.check('collect', case)


def test_ok_of_type_creates_nothing(collect_host):
    collect_host.check('type_dialog')
