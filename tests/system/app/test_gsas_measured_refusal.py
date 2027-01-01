"""Exercise copied GSAS observations and the refusal of in-place GSAS reads."""

import csv
import importlib
import json
import math
import os
import re
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.gsas_measured.patterns import manual_pattern
from tests.fixtures.gsas_measured.refusal_projects import PLAIN, bank_file, columns, stage
from tests.fixtures.online_links.project import NAMES
from tests.fixtures.powder_reader_weights import FORMATS, source_for
from tests.integration.app.online_load_host import run_online_host
from tests.integration.app.test_gsas_measured_app import fit_inputs, inputs
from tests.system.app.test_release_application_behavior import ROOT, run_release_case

VARIANTS = ((1, 'gss'), (1, 'dat'), (2, 'gss'), (2, 'dat'), (1, 'h5'))
# RALF starts enclose 2, 4 and 8 us bins. The final start only closes the last bin.
NORMALIZED = (
    ((3001, 10, 1), (3004, 12, 1), (3010, 16, 1)),
    ((4001, 20, 1), (4004, 24, 1), (4010, 32, 1)),
)


@pytest.fixture
def library():
    return importlib.import_module('edi')


def alt_bank():
    points = ((96000, 20, 2), (96064, 48, 4), (96192, 128, 8), (96448, 1000, 1))
    record = ''.join(f'{x:8d}{y:7.1f}{su:5.1f}' for x, y, su in points)
    return manual_pattern('BANK 1 4 1 RALF 96000 64 96000 0.00067 ALT', record)


def snapshot(project):
    return {
        path.relative_to(project): path.read_bytes()
        for path in project.rglob('*')
        if path.is_file()
    }


def check_link_refusal(message, leaf):
    assert leaf in message and re.search(r'\bGSAS\b', message, re.IGNORECASE), (
        f'The refusal identifies the GSAS format of {leaf}: {message}'
    )
    assert 'copy data into the project' in message.lower() and re.search(
        r'\blink|in place', message, re.IGNORECASE
    ), 'A saved GSAS reference warns about linking and names the Copy data into the project action'


def check_scan_skip(project, leaf):
    """A scan reads a .dat file when its fit gets there and skips a GSAS one, with the reason."""
    with (project / 'analysis/scan-notes.csv').open(newline='') as handle:
        (note,) = csv.DictReader(handle)
    assert Path(note['file_path']).name == leaf and note['skipped_dataset'] == 'True', (
        'The scan notes name the skipped file, and only that one'
    )
    check_link_refusal(note['refusal'], leaf)
    with (project / 'analysis/results.csv').open(newline='') as handle:
        rows = list(csv.DictReader(handle))
    other = NAMES[0]
    assert [Path(row['file_path']).name for row in rows] == [Path(other).name], (
        'The results have a row for the plain file and none for the GSAS file'
    )


def measured(experiment):
    data = experiment.data
    return tuple(zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True))


@pytest.mark.parametrize(('banks', 'extension'), VARIANTS)
def test_python_copies_gsas_and_refuses_a_saved_scan_reference(
    tmp_path, library, banks, extension
):
    single = tmp_path / f'{banks}-banks.{extension}'
    single.write_text(bank_file(banks))
    load = {'name': 'pattern', 'data_path': single, 'beam_mode': 'time-of-flight'}
    if banks == 1:
        observations = [library.ExperimentFactory.from_data_path(**load)]
    else:
        observations = library.ExperimentFactory.banks_from_data_path(**load)
        assert [item.name for item in observations] == ['pattern_bank1', 'pattern_bank2'], (
            'Python exposes both detector bank identities in file order'
        )
    single.unlink()
    assert tuple(map(measured, observations)) == NORMALIZED[:banks], (
        'Python loads normalized bin centres, intensities and errors from the GSAS contents'
    )

    scan, leaf = stage(tmp_path, 'scan', banks, extension)
    if extension == 'dat':
        library.Project.load(scan).analysis.fit(verbosity='off')
        check_scan_skip(scan, leaf)
        return
    before = snapshot(scan)
    with pytest.raises((ValueError, RuntimeError)) as error:
        library.Project.load(scan).analysis.fit(verbosity='off')
    check_link_refusal(str(error.value), leaf)
    assert snapshot(scan) == before, 'The refused saved scan cannot rewrite the project files'


def cli_prefix(command):
    if command == 'python':
        return [sys.executable, '-m', 'edi']
    leaf = 'easydiffraction.exe' if os.name == 'nt' else 'easydiffraction'
    candidates = [
        os.environ.get('EDI_CLI_EXECUTABLE'),
        ROOT / 'build/ci-consumer/cli' / leaf,
        ROOT / 'build/ci/cli' / leaf,
        ROOT / 'build/app/cli' / leaf,
    ]
    binary = next((Path(path) for path in candidates if path and Path(path).is_file()), None)
    assert binary is not None, 'The test exercises the built native measured-data command'
    return [str(binary)]


@pytest.mark.parametrize('command', ['native', 'python'])
@pytest.mark.parametrize(('banks', 'extension'), VARIANTS)
def test_both_commands_refuse_in_place_gsas_file_and_scan_references(
    tmp_path, command, banks, extension
):
    prefix = cli_prefix(command)
    for multiple in (False, True):
        operation = 'fit' if command == 'native' or multiple else 'calc'
        project, leaf = stage(tmp_path, 'scan' if multiple else 'single', banks, extension)
        before = snapshot(project)
        skipped = multiple and extension == 'dat'
        options = ['--cores', '1', '--dry'] if operation == 'fit' else []
        if skipped:
            options = ['--cores', '1']
        run = subprocess.run(
            [*prefix, operation, str(project), *options]
            if skipped
            else [*prefix, operation, str(project), '--verbosity', 'off', *options],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        output = run.stdout + run.stderr
        if skipped:
            assert run.returncode == 0, f'{command} fits the plain file of the scan: {output}'
            check_scan_skip(project, leaf)
            if command == 'python':
                check_link_refusal(output, leaf)
            continue
        assert run.returncode != 0, f'{command} {operation} must refuse the GSAS input: {output}'
        check_link_refusal(output, leaf)
        assert snapshot(project) == before, (
            'Refusing a saved GSAS source preserves its project files'
        )


def test_both_commands_name_the_file_a_scan_skipped_and_the_reason(tmp_path):
    told = {}
    for command in ('python', 'native'):
        root = tmp_path / command
        root.mkdir()
        project, leaf = stage(root, 'scan', 1, 'dat')
        run = subprocess.run(
            [*cli_prefix(command), 'fit', str(project), '--cores', '1'],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        assert run.returncode == 0, f'{command} fits the plain file: {run.stdout}{run.stderr}'
        lines = [line.rstrip() for line in run.stdout.splitlines()]
        start = next((n for n, line in enumerate(lines) if line.startswith('Skipped: ')), None)
        assert start is not None, f'{command} tells of the skipped file: {run.stdout}'
        told[command] = lines[start : start + 4]
        skipped, refused, reason, notes = told[command]
        assert skipped.startswith('Skipped: 1 file(s) '), 'One file of the scan was skipped'
        assert refused.startswith('Refused: 1 file(s)'), 'The reason follows for one file'
        assert reason.startswith(f'  {leaf}: '), 'The line of the reason begins with the file'
        check_link_refusal(reason, leaf)
        assert notes == '(analysis/scan-notes.csv)', 'The place of the scan notes ends the lines'
    assert told['native'] == told['python'], 'Both commands tell it in the same words'


def test_bank_in_a_plain_column_comment_changes_no_values(tmp_path, library):
    files = [tmp_path / 'plain.dat', tmp_path / 'comment.dat']
    files[0].write_text(columns(PLAIN))
    files[1].write_text('# The detector bank was recorded separately\n' + columns(PLAIN))
    title = tmp_path / 'title.dat'
    title.write_text('BANK is a label on this plain column file\n' + columns(PLAIN))
    for file in [*files, title]:
        data = library.ExperimentFactory.from_data_path(
            name='pattern', data_path=file, beam_mode='time-of-flight'
        ).data
        observed = tuple(
            zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True)
        )
        assert observed == PLAIN, (
            'A plain measured file retains the authored columns with either header'
        )


@pytest.mark.parametrize('extension', ['dat', 'h5'])
def test_python_explains_packed_gsas_holds_powder_patterns(tmp_path, library, extension):
    file = tmp_path / f'reflections.{extension}'
    file.write_text(alt_bank())
    with pytest.raises((ValueError, RuntimeError)) as error:
        library.ExperimentFactory.from_data_path(
            name='pattern',
            data_path=file,
            sample_form='single crystal',
            beam_mode='constant wavelength',
        )
    message = str(error.value)
    assert file.name in message and re.search(
        r'powder patterns.*reflections', message, re.IGNORECASE
    ), 'The reflection loader identifies the file and explains that GSAS holds powder patterns'


def test_fullprof_project_still_imports_its_gsas_data(tmp_path, library):
    source = ROOT / 'knowledge/fitting/fullprof/pd-neut-tof_ceo2-pearl_polynomial/Ceo2_PEARL.pcr'
    control = (
        source
        .read_text()
        .replace(' -3  10 ', ' -3  14 ', 1)
        .replace('DAT-file: full-fit.dat', 'DAT-file: raw.dat', 1)
    )
    (tmp_path / 'pearl.pcr').write_text(control)
    (tmp_path / 'raw.dat').write_text(bank_file(1))
    data = library.Project.load(tmp_path / 'pearl.pcr').experiments[0].data
    assert list(data.axis()) == [3000, 3002, 3006], (
        'FullProf reads the authored RALF coordinates and omits the final edge'
    )
    assert list(data.intensity_meas) == [10000, 12000, 16000], (
        'FullProf still converts the integrated counts with the authored forward bin widths'
    )
    assert list(data.intensity_meas_su) == [1000, 1000, 1000], (
        'FullProf still applies the same bin widths to uncertainty'
    )


def series_inputs(tmp_path):
    scans = tmp_path / 'scans'
    scans.mkdir()
    scan_names = ('01-data.gsa', '02-data.gsa')
    for name in scan_names:
        (scans / name).write_text(bank_file(1))
    (scans / 'excluded.raw').write_bytes(b'\x00\x01instrument binary')
    raw_dir = tmp_path / 'raw-folder'
    raw_dir.mkdir()
    raw_names = ('01-data.raw', '02-data.raw')
    for name in raw_names:
        (raw_dir / name).write_text(bank_file(1))
    (raw_dir / '03-binary.raw').write_bytes(b'\x00\x01instrument binary')
    jointly_named = ['run01.gss', 'run02.gss', 'run01.fxye', 'run02.fxye']
    higher_counts = (
        bank_file(1)
        .replace('3000 20 2', '3000 40 2')
        .replace('3002 48 4', '3002 96 4')
        .replace('3006 128 8', '3006 256 8')
    )
    for index, name in enumerate(jointly_named):
        (tmp_path / name).write_text(bank_file(1) if index < 2 else higher_counts)
    return {
        'scanFolder': scans.as_uri(),
        'scanFiles': [(scans / name).as_uri() for name in scan_names],
        'rawFolder': raw_dir.as_uri(),
        'rawFiles': [(raw_dir / name).as_uri() for name in raw_names],
        'joint': [(tmp_path / name).as_uri() for name in jointly_named],
        'jointRows': [
            NORMALIZED[0],
            NORMALIZED[0],
            ((3001, 20, 1), (3004, 24, 1), (3010, 32, 1)),
            ((3001, 20, 1), (3004, 24, 1), (3010, 32, 1)),
        ],
    }


@pytest.mark.parametrize(
    'test',
    [
        'test_copies_gsas',
        'test_refuses_unsupported_gsas',
        'test_refuses_non_template_members',
        'test_refuses_banks_without_a_calibration',
        'test_scan_keeps_a_small_uncertainty',
        'test_copies_folder_scan_and_joint_series',
        'test_refuses_separate_nexus_scan_members',
        'test_preserves_plain_columns',
    ],
)
def test_app_gsas_copies_refusals_and_plain_headers(tmp_path, test):
    files = {}
    for banks, extension in VARIANTS:
        file = tmp_path / f'{banks}-banks.{extension}'
        file.write_text(bank_file(banks))
        files[file.name] = file.as_uri()
    plain = tmp_path / 'plain.dat'
    plain.write_text(columns(PLAIN))
    comment = tmp_path / 'comment.dat'
    comment.write_text('# The detector bank was recorded separately\n' + columns(PLAIN))
    title = tmp_path / 'title.dat'
    title.write_text('BANK is a label on this plain column file\n' + columns(PLAIN))
    folder = tmp_path / 'folder'
    folder.mkdir()
    (folder / '01-good.dat').write_text(columns(PLAIN))
    (folder / '02-good.dat').write_text(columns(PLAIN))
    (folder / '03-gsas.gsa').write_text(bank_file(1))
    invalid = {
        'unsupported.gss': manual_pattern(
            'BANK 1 3 1 LOG6 3000 102.4 0 0 STD', ' 1   100 1    81 1    64'
        ),
        'truncated.gss': bank_file(1).replace('BANK 1 4 4', 'BANK 1 9 9'),
        'tiny.gss': bank_file(1).replace('3006 128 8', '3006 128 0.0004'),
        'logarithmic.gss': bank_file(1).replace(
            'RALF 96000 64 96000 0.00069', 'SLOG 3000 3014 0.00067 0'
        ),
    }
    for name, body in invalid.items():
        (tmp_path / name).write_text(body)
    crystal = tmp_path / 'crystal.dat'
    crystal.write_text(alt_bank())
    disguised = tmp_path / 'crystal.h5'
    disguised.write_text(alt_bank())
    # Alike but for the run number: the digit of an .h5 name would keep them from forming a series.
    nexus_files = []
    for name in ('run01.bank1.nxs', 'run01.bank2.nxs', 'run02.bank1.nxs', 'run02.bank2.nxs'):
        path = tmp_path / name
        path.write_bytes((ROOT / 'tests/fixtures/online_links/tof_bank.h5').read_bytes())
        nexus_files.append(path.as_uri())
    (tmp_path / 'gsas.json').write_text(
        json.dumps({
            'banks': files,
            'plain': plain.as_uri(),
            'comment': comment.as_uri(),
            'title': title.as_uri(),
            'rows': PLAIN,
            'normalized': NORMALIZED,
            'invalid': {name: (tmp_path / name).as_uri() for name in invalid},
            'folder': folder.as_uri(),
            **series_inputs(tmp_path),
            'crystal': [crystal.as_uri(), disguised.as_uri()],
            'nexus': nexus_files,
        })
    )
    run_release_case(tmp_path, 'gsas_measured_refusal', 'GsasMeasuredRefusal', test)


@pytest.mark.parametrize('kind', ['scan', 'series'])
def test_fits_a_later_gsas_point_after_saving_and_reopening(tmp_path, kind):
    mailbox, project = tmp_path / 'host', tmp_path / 'project'
    inputs(mailbox, project, fitting=True)
    with run_online_host(
        mailbox, load_groups_only=True, session_type='GsasMeasuredSession', failure_entries=False
    ) as host:
        host.check('fit_reopened', kind)


def stage_gsas_zero_count(mailbox, project, case):
    fit_inputs(mailbox, project)
    banked = case.startswith('banked')
    reread = case == 'scan-reread'
    control = case.endswith(('measured', 'counting')) or reread
    if banked:
        experiment = next((project / 'experiments').glob('*.edi'))
        first = experiment.read_text(encoding='ascii')
        second = re.sub(r'^data_\S+', 'data_south', first, count=1)
        second = second.replace(
            '_instrument.setup_twotheta_bank 90', '_instrument.setup_twotheta_bank 120'
        )
        (project / 'experiments/south.edi').write_text(second, encoding='ascii')
    # No count at all, whatever its uncertainty: nothing was measured.
    bad = [(12000, 0, 0), (12001, 0, 1), (12002, 0, 0)]
    healthy = [(12000, 10, 2), (12001, 20, 2), (12002, 30, 2)]
    first = [(12000, 80, 0), (12001, 25, 2), (12002, 80, 0)]
    if case.endswith('counting'):
        # The counts have no usable uncertainty, so the column counts as missing (ADR-0126) and
        # they are measured points with their square root. The zero count is still not measured.
        first = [(12000, 80, 0), (12001, 0, 1), (12002, 80, 0)]
    later = [(12000, 80, 0), (12001, 35, 2), (12002, 80, 0)]
    if reread:
        # Two more measured bins give the constant fit positive residual degrees of freedom.
        first += [(12003, 35, 2), (12004, 30, 2)]
        later += [(12003, 45, 2), (12004, 40, 2)]
    expected_mean = sum(y / sigma**2 for _, y, sigma in later if sigma) / sum(
        1 / sigma**2 for _, _, sigma in later if sigma
    )
    bad_point = 2 if case == 'scan-later-refused' else 1
    files = []
    for bank, angle in enumerate((90, 120) if banked else (90,), 1):
        for point in (1, 2):
            path = mailbox / (f'{1000 + point}-{bank}.gss' if banked else f'detector-{point}.gss')
            rows = (first if point == 1 else later) if bank == 1 and control else healthy
            if bank == 1 and not control and point == bad_point:
                rows = bad
            path.write_text(
                f'Authored detector\n# Total flight path 42.0m, tth {angle}deg, DIFC 5000.0\n'
                f'BANK 1 {len(rows) + 1} {len(rows) + 1} RALF 383984 32 383984 0.0000833 FXYE\n'
                + ''.join(f'{x - 0.5} {y} {sigma}\n' for x, y, sigma in rows)
                + f'{rows[-1][0] + 0.5} 0 0\n',
                encoding='ascii',
            )
            files.append(path.as_uri())
    (mailbox / 'gsas-zero-count.json').write_text(
        json.dumps({
            'project': project.as_uri(),
            'files': files,
            'names': [file.rsplit('/', 1)[1] for file in files],
            'banked': banked,
            'control': control,
            'reread': reread,
            'badPoint': bad_point - 1,
            'positiveRows': [(x, y, math.sqrt(y)) for x, y, _ in first if y]
            if case.endswith('counting')
            else first,
            'zeroRows': [(x, 0, 0) for x, _, _ in bad],
            'healthyRows': healthy,
            'leaf': f'{1000 + bad_point}-1' if banked else f'detector-{bad_point}',
            'laterRows': later,
            'laterMean': expected_mean,
        }),
        encoding='ascii',
    )


def check_zero_file_is_in_no_fit(project, case):
    """The file of zero counts has no row in the results; the scan's notes name it as skipped."""
    with (project / 'analysis/results.csv').open(newline='') as handle:
        rows = list(csv.DictReader(handle))
    with (project / 'analysis/scan-notes.csv').open(newline='') as handle:
        notes = list(csv.DictReader(handle))
    skipped = {Path(note['file_path']).stem for note in notes if note['skipped_dataset'] == 'True'}
    (row,) = rows
    assert row['fit_result.success'] == 'True', 'The fit of the healthy file succeeded'
    if case.startswith('banked'):
        assert row['point'] == '1002', 'Only the position without a bank of zeros is fitted'
        assert skipped == {'1001-1', '1001-2'}, (
            'The notes name both files of the position left out'
        )
        assert all(
            "'1001-1.xye' has no intensity above zero" in note['refusal'] for note in notes
        ), 'The notes name the bank of zeros as the reason'
        return
    bad, good = ('2', '1') if 'later' in case else ('1', '2')
    assert Path(row['file_path']).stem == f'detector-{good}', 'Only the healthy file is fitted'
    assert skipped == {f'detector-{bad}'}, 'The notes name the file of zeros, and only that one'


@pytest.mark.parametrize(
    'case',
    [
        'banked-refused',
        'scan-first-refused',
        'scan-later-refused',
        'banked-counting',
        'scan-counting',
        'banked-measured',
        'scan-measured',
        'scan-reread',
    ],
)
def test_gsas_zero_count_cannot_make_dead_rows_measured(tmp_path, case):
    mailbox, project = tmp_path / 'host', tmp_path / 'project'
    mailbox.mkdir()
    stage_gsas_zero_count(mailbox, project, case)
    with run_online_host(
        mailbox, load_groups_only=True, session_type='GsasMeasuredSession', failure_entries=False
    ) as host:
        host.check('zero_count_cannot_measure_bank')
    if case.endswith('refused'):
        check_zero_file_is_in_no_fit(project, case)


def test_plain_duplicate_fit_uses_only_the_measured_retained_rows(tmp_path):
    mailbox, project = tmp_path / 'host', tmp_path / 'project'
    mailbox.mkdir()
    fit_inputs(mailbox, project)
    rows = [
        (12000, 10, 1),
        (12001, 1, 0),
        (12001, 19981, 1),
        (12002, 0, 0),
        (12002, 50, 1),
        (12003, 70, 1),
        (12003, 1, 0),
        (12004, 10, 1),
    ]
    source = mailbox / 'held-rows.xye'
    source.write_text(''.join(f'{x} {y} {sigma}\n' for x, y, sigma in rows), encoding='ascii')
    # Of a repeated position the first row with an uncertainty is held, wherever it stands.
    expected = [rows[i] for i in (0, 2, 4, 5, 7)]
    measured = [y for _, y, sigma in expected if sigma == 1]
    (mailbox / 'duplicate-fit.json').write_text(
        json.dumps({
            'project': project.as_uri(),
            'source': source.as_uri(),
            'rows': expected,
            'mean': sum(measured) / len(measured),
        }),
        encoding='ascii',
    )
    with run_online_host(
        mailbox, load_groups_only=True, session_type='GsasMeasuredSession', failure_entries=False
    ) as host:
        host.check('plain_duplicate_fit')


@pytest.mark.parametrize('reader', FORMATS)
def test_powder_reader_preserves_unmeasured_membership(tmp_path, reader):
    mailbox, project = tmp_path / 'host', tmp_path / 'project'
    mailbox.mkdir()
    source, rows, dead, direct = source_for(mailbox, reader)
    if not direct:
        fit_inputs(mailbox, project)
    (mailbox / 'powder-reader.json').write_text(
        json.dumps({
            'project': project.as_uri(),
            'source': source.as_uri(),
            'direct': direct,
            'rows': rows,
            'dead': dead,
            'zeroWeightRegion': reader == 'gsas-ii',
        }),
        encoding='ascii',
    )
    with run_online_host(
        mailbox, load_groups_only=True, session_type='GsasMeasuredSession', failure_entries=False
    ) as host:
        host.check('powder_reader_weights')
