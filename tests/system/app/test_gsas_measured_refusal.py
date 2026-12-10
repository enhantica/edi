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
    assert re.search(r'\bGSAS\b', message, re.IGNORECASE), (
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
    for operation in ('calc', 'fit'):
        project, leaf = stage(tmp_path, operation, banks, extension, multiple=operation == 'fit')
        options = ['--cores', '1'] if operation == 'fit' else []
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
    for file in files:
        data = library.ExperimentFactory.from_data_path(
            name='pattern', data_path=file, beam_mode='time-of-flight'
        ).data
        observed = tuple(
            zip(data.axis(), data.intensity_meas, data.intensity_meas_su, strict=True)
        )
        assert observed == PLAIN, (
            'A plain measured file retains the authored columns with either header'
        )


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
    (tmp_path / 'gsas.json').write_text(
        json.dumps({
            'banks': files,
            'plain': plain.as_uri(),
            'comment': comment.as_uri(),
            'rows': PLAIN,
        })
    )
    for test in ('test_refuses_gsas', 'test_preserves_plain_columns'):
        run_release_case(tmp_path, 'gsas_measured_refusal', 'GsasMeasuredRefusal', test)
