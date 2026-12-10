"""Keep GSAS banks out of the plain measured-data reader until it can import them."""

import importlib
import json
import os
import re
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.online_links.project import (
    NAMES,
    link_experiment,
    scan_project,
    write_members,
)
from tests.system.app.test_release_application_behavior import ROOT, run_release_case

VARIANTS = ((1, 'gss'), (1, 'dat'), (2, 'gss'), (2, 'dat'))
PLAIN = ((3000, 20, 2), (3002, 48, 4), (3006, 128, 8), (3014, 1000, 1))


@pytest.fixture
def library():
    return importlib.import_module('edi')


def columns(rows):
    return ''.join(f'{x} {y} {su}\n' for x, y, su in rows)


def bank_file(banks):
    return 'Synthetic TOF counts integrated over bin widths\n' + ''.join(
        f'BANK {number} 4 4 RALF {(3000 + offset) * 32} 64 96000 0.00069 FXYE\n'
        + columns((x + offset, y * number, su) for x, y, su in PLAIN)
        for number, offset in enumerate((0, 1000)[:banks], 1)
    )


def alt_bank():
    return (
        'Synthetic GSAS ALT packed data\n'
        'BANK 1 4 4 RALF 1 1 1 0.00069 ALT\n'
        '1 0 0 120 4 1\n'
        '0 1 0 144 6 1\n'
    )


def stage(tmp_path, name, banks, extension, *, multiple):
    project = tmp_path / name
    members = scan_project(project, template=NAMES[0] if multiple else None)
    leaf = f'p002-{banks}-banks.{extension}'
    body = bank_file(banks).encode()
    if multiple:
        write_members(project, {NAMES[0]: members[NAMES[0]], leaf: body})
    else:
        analysis = project / 'analysis/analysis.edi'
        analysis.write_text('_edi.schema_version 3\n_fitting_mode.type single\n')
        (project / leaf).write_bytes(body)
        link_experiment(project, path=leaf)
    return project, leaf


def check_refusal(message, leaf):
    assert leaf in message and re.search(r'\bGSAS\b', message, re.IGNORECASE), (
        f'The refusal identifies the GSAS format of {leaf}: {message}'
    )
    assert all(
        re.search(pattern, message, re.IGNORECASE)
        for pattern in (
            r'\b(?:export|convert)\b',
            r'\bbanks?\b',
            r'\b(?:x\W+y|three columns|3 columns)\b',
            r'\b(?:s\.?\s*u\.?|sigma|uncertaint\w*)\b',
            r'(?:\bper\s+|/\s*)(?:microseconds?|[\u00b5\u03bcu]s)\b',
        )
    ), (
        'The user is told to export x, y and uncertainty per bank with intensity per microsecond: '
        + message
    )


@pytest.mark.parametrize(('banks', 'extension'), VARIANTS)
def test_python_refuses_gsas_as_one_file_and_as_a_scan_member(tmp_path, library, banks, extension):
    single = tmp_path / f'{banks}-banks.{extension}'
    single.write_text(bank_file(banks))
    with pytest.raises((ValueError, RuntimeError)) as error:
        library.ExperimentFactory.from_data_path(
            name='pattern', data_path=single, beam_mode='time-of-flight'
        )
    check_refusal(str(error.value), single.name)

    scan, leaf = stage(tmp_path, 'scan', banks, extension, multiple=True)
    with pytest.raises((ValueError, RuntimeError)) as error:
        library.Project.load(scan).analysis.fit(verbosity='off')
    check_refusal(str(error.value), leaf)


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
def test_both_commands_refuse_gsas_as_one_file_and_as_a_scan_member(
    tmp_path, command, banks, extension
):
    prefix = cli_prefix(command)
    for multiple in (False, True):
        operation = 'fit' if command == 'native' or multiple else 'calc'
        project, leaf = stage(
            tmp_path, 'scan' if multiple else 'single', banks, extension, multiple=multiple
        )
        options = ['--cores', '1', '--dry'] if operation == 'fit' else []
        run = subprocess.run(
            [*prefix, operation, str(project), '--verbosity', 'off', *options],
            capture_output=True,
            text=True,
            timeout=30,
            check=False,
        )
        output = run.stdout + run.stderr
        assert run.returncode != 0, f'{command} {operation} must refuse the GSAS input: {output}'
        check_refusal(output, leaf)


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
def test_python_refuses_packed_gsas_before_reflection_and_suffix_dispatch(
    tmp_path, library, extension
):
    file = tmp_path / f'reflections.{extension}'
    file.write_text(alt_bank())
    with pytest.raises((ValueError, RuntimeError)) as error:
        library.ExperimentFactory.from_data_path(
            name='pattern',
            data_path=file,
            sample_form='single crystal',
            beam_mode='constant wavelength',
        )
    check_refusal(str(error.value), file.name)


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


def test_app_refuses_gsas_and_keeps_plain_bank_comments(tmp_path):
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
    (folder / '02-gsas.dat').write_text(bank_file(2))
    jointly_named = ['run01.bank1.dat', 'run01.bank2.dat', 'run02.bank1.dat', 'run02.bank2.dat']
    for index, name in enumerate(jointly_named):
        (tmp_path / name).write_text(bank_file(1) if index == 3 else columns(PLAIN))
    crystal = tmp_path / 'crystal.dat'
    crystal.write_text(alt_bank())
    disguised = tmp_path / 'crystal.h5'
    disguised.write_text(alt_bank())
    nexus_files = []
    for name in ('run01.bank1.nxs', 'run01.bank2.h5', 'run02.bank1.nxs', 'run02.bank2.h5'):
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
            'folder': folder.as_uri(),
            'joint': [(tmp_path / name).as_uri() for name in jointly_named],
            'crystal': [crystal.as_uri(), disguised.as_uri()],
            'nexus': nexus_files,
        })
    )
    for test in (
        'test_refuses_gsas',
        'test_refuses_non_template_members',
        'test_refuses_separate_nexus_scan_members',
        'test_preserves_plain_columns',
    ):
        run_release_case(tmp_path, 'gsas_measured_refusal', 'GsasMeasuredRefusal', test)
