"""Gate 2: three real interfaces agree with explicitly labelled regression pins."""

import json
import math
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

import edi
import pytest

from tests.fixtures.tutorial_cases.contract import CASES, CONTRACT, ROOT
from tests.fixtures.tutorial_cases.notebook_fit import local_collection
from tests.fixtures.tutorial_cases.pins import compare_regression_pin, machine_values, pinned_start
from tools.checks.cli_projects import fit_template_only

# The end of this scan depends on the machine: its last file is measured above the ordering
# temperature, where the magnetic moments go to zero and the chi-square is almost flat. From 24
# starts, each moved by at most a millionth, the fits ended within 0.32 % of each other. The bound
# is about one and a half times that, and below the 0.66 % the fit is higher after its first step.
WIDEST_END = {'pd-neut-cwl_cosio-d20_scan-213f': 0.005}

# The app carries the start of each lesson itself (edi_lesson_start in app/CMakeLists.txt) and
# opens it before any collection. It is the published start, and the pins belong to the fixed one.
LESSON_STARTS = re.search(
    r'set\(_lesson_starts ([^)]*)\)', (ROOT / 'app/CMakeLists.txt').read_text(encoding='utf-8')
)[1].split()


def initial_parameters(project):
    document = json.loads(project.report.model().to_json())
    return document['parameters']


def calculation_record(project):
    project.analysis.calculate()
    values = []
    for experiment in project.experiments:
        data = (
            experiment.refln
            if experiment.experiment_type.sample_form == edi.SampleFormEnum.SINGLE_CRYSTAL
            else experiment.data
        )
        values.extend(data.intensity_calc)
    return {'n_points': len(values), 'checksum': sum(values)}


def belongs_to_the_template(case):
    path = ROOT / 'tests/fixtures/projects' / case / 'expected.json'
    return json.loads(path.read_text(encoding='utf-8')).get('template', False)


@pytest.fixture(scope='module')
def collection_factory(tmp_path_factory):
    cached = []

    def get():
        if not cached:
            cached.append(
                local_collection(tmp_path_factory.mktemp('case-pin-collection'), fixed=True)
            )
        return cached[0]

    return get


def app_result(case, simulation, tmp_path, collection, project):
    candidates = (
        [Path(os.environ['EDI_APP_TEST_RUNNER'])]
        if 'EDI_APP_TEST_RUNNER' in os.environ
        else [
            ROOT / 'build/app/app/edi_app_tests',
            ROOT / 'build/app/edi_app_tests',
        ]
    )
    binary = next((path for path in candidates if path.is_file()), None)
    assert binary is not None, (
        'Gate 2: app-build must provide the real Qt host for example fitting'
    )
    receipt = tmp_path / 'app.json'
    env = {
        **os.environ,
        'QT_QPA_PLATFORM': 'offscreen',
        'QT_QUICK_BACKEND': 'software',
        # The examples of this checkout, as Python and the CLI open them, not the published ones.
        'EDI_ONLINE_SOURCES': f'easydiffraction={collection.as_uri()}/',
        'EDI_CASE_PIN_ID': case,
        'EDI_CASE_PIN_OPERATION': 'calc' if simulation else 'fit',
        'EDI_CASE_PIN_RECEIPT': str(receipt),
        'EDI_CASE_PIN_PROJECT': str(project) if case in LESSON_STARTS else '',
        'OMP_NUM_THREADS': '1',
        'OPENBLAS_NUM_THREADS': '1',
    }
    result = 'template' if belongs_to_the_template(case) else 'example'
    run = subprocess.run(
        [
            str(binary),
            '-input',
            str(ROOT / 'tests/system/app/tst_case_regression_pin.qml'),
            f'CaseRegressionPin::test_real_app_{result}_result',
            '-o',
            '-,txt',
        ],
        env=env,
        capture_output=True,
        text=True,
        check=False,
        timeout=3600,
    )
    assert run.returncode == 0 and receipt.is_file(), (
        'Gate 2: the app must actually open and run this bundled case: '
        + case
        + run.stdout
        + run.stderr
    )
    document = json.loads(receipt.read_text())
    assert document['case'] == case and document['operation'] == (
        'calc' if simulation else 'fit'
    ), 'Gate 2: the app receipt identifies the actual requested example and operation'
    assert document['completed'] is True, (
        'Gate 2: the app worker must finish before comparing values'
    )
    return document


@pytest.mark.parametrize('case', CASES)
@pytest.mark.parametrize('surface', ['cli', 'python', 'app'])
def test_each_interface_matches_its_committed_regression_pin(
    case, surface, tmp_path, collection_factory
):
    quantities = pinned_start(case, fixed=True)
    simulation = case in CONTRACT['simulations']
    source = ROOT / 'tests/fixtures/projects' / case / 'project'
    destination = tmp_path / case / 'project'
    shutil.copytree(source, destination)
    if belongs_to_the_template(case):
        # The pins are those of the scan's template file fitted alone, not of its last file.
        shutil.copytree(source.parent / 'scan', destination.parent / 'scan')
        fit_template_only(destination, source.parent)
    before = {p.relative_to(source): p.read_bytes() for p in source.rglob('*') if p.is_file()}
    if surface == 'cli':
        operation = 'calc' if simulation else 'fit'
        run = subprocess.run(
            [
                sys.executable,
                '-m',
                'edi',
                operation,
                str(destination),
                '--report',
                'machine',
                '--verbosity',
                'full',
            ],
            env={**os.environ, 'OMP_NUM_THREADS': '1', 'OPENBLAS_NUM_THREADS': '1'},
            capture_output=True,
            text=True,
            check=False,
            timeout=3600,
        )
        assert run.returncode == 0, (
            'Gate 2: the real CLI must finish the example: ' + run.stdout + run.stderr
        )
        actual = machine_values(run.stdout)
    elif surface == 'python':
        project = edi.Project.load(destination)
        if simulation:
            actual = calculation_record(project)
        else:
            result = project.analysis.fit()
            actual = machine_values(edi.machine_report(project, result, edi.VerbosityEnum.FULL))
    else:
        expected_start = initial_parameters(edi.Project.load(source))
        document = app_result(case, simulation, tmp_path, collection_factory(), destination)
        assert document['initial_parameters'] == expected_start, (
            'Gate 2: the app bundle starts with the same values and flags as Python and CLI'
        )
        actual = machine_values(document['machine'])
    if case in WIDEST_END:
        assert math.isclose(
            float(actual['reduced_chi_square']),
            quantities['reduced_chi_square']['value'],
            rel_tol=WIDEST_END[case],
        ), 'Gate 2: on every machine the scan ends near its regression pin'
    compare_regression_pin(actual, quantities)
    assert before == {
        p.relative_to(source): p.read_bytes() for p in source.rglob('*') if p.is_file()
    }, 'Gate 2: fitting disposable examples must preserve the committed starting project'


@pytest.mark.parametrize('damage', ['unchanged', 'structure', 'analysis', 'extra-file'])
def test_catalogue_fit_policy_admits_only_whole_declared_starts(tmp_path, damage):
    source = ROOT / 'tests/fixtures/projects/pd-neut-cwl_lbco-hrpt/project'
    destination = tmp_path / 'project'
    shutil.copytree(source, destination)
    if damage == 'extra-file':
        (destination / 'unexpected.edi').write_text('data_unregistered\n')
    elif damage != 'unchanged':
        folder = 'structures' if damage == 'structure' else 'analysis'
        path = next((destination / folder).glob('*.edi'))
        path.write_text(path.read_text() + '\n# unregistered recipe or data mutation\n')
    project = edi.Project.load(destination)
    with pytest.raises((TypeError, RuntimeError)) as caught:
        project.fit(case_gate_invalid_operand=True)
    expected = 'TypeError' if damage == 'unchanged' else 'FitPolicyViolation'
    assert type(caught.value).__name__ == expected, (
        'Gate 2: exact catalogue admission reaches operand validation; '
        'every altered copy is refused before fitting'
    )
