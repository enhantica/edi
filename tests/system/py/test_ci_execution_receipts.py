"""The shipped suite drivers preserve selection and propagate actual process results.

The superseded JSON execution-report interface is not part of the reshaped task.
These controls execute the shipped Bash drivers; only the expensive suite process
is replaced with an independently observed exit/argument transport.
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
from pathlib import Path

import pytest

from tests.fixtures.native_process import environment_bash

ROOT = Path(__file__).resolve().parents[3]
SHIPPED = json.loads((ROOT / 'tests/fixtures/ci_cadence/shipped-policy.json').read_text())
REPO = SHIPPED['repo']
MODES = ['all', 'nightly'] if REPO == 'crysta' else ['1', '2', '3']
NIGHTLY_GROUP = 'nightly' if REPO == 'crysta' else 'nightly-only'
CIF_MODULES = (
    'tests/integration/py/test_cif_import_contract.py',
    'tests/system/py/test_cif_public_entrances.py',
)
LICENCE_MODULE = 'tests/system/py/test_distribution_licences.py'
# Slow files beside the tiers: the core tests run them at night, so a deferral names them too.
SLOW_BESIDE_THE_TIERS = (
    'tests/test_bond_rules.py',
    'tests/test_fullprof_calibration_interchange.py',
    'tests/test_linked_scan_refit.py',
    'tests/test_undo_fit_restores_intensities.py',
    'tests/test_undo_sequence_restores_replaced_rows.py',
    'tests/fixtures/symmetry_mode_fitting/check_phase_profile_roundtrip.py',
)


def execute(tmp_path, mode, skip, result, *, empty=False):
    tools = tmp_path / 'tools/ci'
    tools.mkdir(parents=True)
    tests = tmp_path / 'tests'
    tests.mkdir()
    policy = json.loads((ROOT / 'tests/test-groups.json').read_text())
    if empty:
        policy['groups'][NIGHTLY_GROUP]['paths'] = []
    (tests / 'test-groups.json').write_text(json.dumps(policy))
    name = 'python-tiers.sh' if REPO == 'crysta' else 'system-tests-part.sh'
    driver = tools / name
    shutil.copyfile(ROOT / 'tools/ci' / name, driver)
    binary = tmp_path / 'bin'
    binary.mkdir()
    output = tmp_path / 'calls.json'
    endpoint = binary / ('coverage' if REPO == 'crysta' else 'python')
    endpoint.write_text(
        '#!' + sys.executable + '\n'
        'import json, os, sys\n'
        'if sys.argv[1:2] == ["-c"]:\n'
        ' os.execv(sys.executable, [sys.executable, *sys.argv[1:]])\n'
        'with open(os.environ["CADENCE_ARGUMENTS"], "w") as f:\n'
        ' json.dump({"args": sys.argv[1:], "part": os.environ.get("EDI_SYSTEM_PART")},f)\n'
        'sys.exit(int(os.environ["CADENCE_RESULT"]))\n',
        newline='\n',
    )
    endpoint.chmod(0o755)
    if REPO == 'crysta':
        (binary / 'python').symlink_to(sys.executable)
    selection_env = (
        {'CRYSTA_SKIP_NIGHTLY_GROUP': str(skip).lower()}
        if REPO == 'crysta'
        else {'EDI_RUN_NIGHTLY_ONLY': str(not skip).lower()}
    )
    child = subprocess.run(
        [environment_bash(), str(driver), mode, *(['3'] if REPO == 'edi' else [])],
        cwd=tmp_path,
        env={
            **os.environ,
            'PATH': str(binary) + ':/usr/bin:/bin',
            **selection_env,
            # The part takes a recorded transport it is given; only then does it build none here.
            'EDI_TRANSPORT_FIXTURE_DIR': str(tmp_path / 'recorded-transport'),
            'CADENCE_ARGUMENTS': str(output),
            'CADENCE_RESULT': str(result),
        },
        capture_output=True,
        text=True,
        check=False,
        timeout=3,
    )
    receipt = json.loads(output.read_text()) if output.exists() else None
    return child.returncode, receipt


@pytest.mark.parametrize('mode', MODES)
@pytest.mark.parametrize('skip', [False, True], ids=['full-cohort', 'pr-deferral'])
@pytest.mark.parametrize('result', [0, 23], ids=['passed', 'failed'])
def test_shipped_driver_executes_exact_selection_and_preserves_exit(tmp_path, mode, skip, result):
    code, receipt = execute(tmp_path, mode, skip, result)
    assert code == result, 'shipped suite driver propagates the actual executed process result'
    assert receipt is not None, 'a declared cohort reaches the actual suite process boundary'
    args = receipt['args']
    frozen = json.loads(SHIPPED['files']['tests/test-groups.json'])['groups'][NIGHTLY_GROUP][
        'paths'
    ]
    approved = json.loads((ROOT / 'tests/fixtures/joint_series/cadence.json').read_text())
    assert set(frozen) <= set(approved['inherited_paths']), (
        'The independent pre-feature policy must retain every shipped nightly deferral'
    )
    deferred = approved['inherited_paths'] + approved['nightly_additions'] + approved['slow_paths']
    deferred += SLOW_BESIDE_THE_TIERS if REPO == 'edi' else ()
    ignored = [arg for arg in args if arg.startswith('--ignore=')]
    expected_ignored = (
        ['--ignore=' + path for path in deferred] if skip and mode != 'nightly' else []
    )
    if REPO == 'edi':
        expected_ignored[:0] = ['--ignore=' + path for path in CIF_MODULES]
        expected_ignored.extend([
            '--ignore=tests/system/app',
            '--ignore=' + LICENCE_MODULE,
            '--ignore=tests/system/py/test_survey_events.py',
        ])
    assert ignored == expected_ignored, (
        'only the independently declared CIF, nightly, slow, app, licence and browser paths '
        'can leave the declared system cohort'
    )
    selected = [arg for arg in args if arg.startswith('tests/')]
    if REPO == 'crysta':
        expected = (
            frozen
            if mode == 'nightly'
            else ['tests/unit/py', 'tests/integration/py', 'tests/system/py', 'tests/fitting']
        )
        assert args[:4] == ['run', '-m', 'pytest', '-q'], (
            'the Crysta driver executes its pytest process under coverage'
        )
    else:
        expected = ['tests/system']
        assert args[:2] == ['-m', 'pytest'], 'the Edi driver executes pytest'
        assert receipt['part'] == f'{mode}/3' and 'tools.ci.system_split' in args, (
            'The splitter receives the partition and its declared total in the environment'
        )
    assert selected == expected, 'shipped full and deferred selections retain their exact roots'
    assert not {'--collect-only', '-m', '-k'} & set(args[args.index('pytest') + 1 :]), (
        'a suite executes its whole cohort without marker or keyword pruning'
    )


def test_empty_deferred_cohort_refuses_before_execution(tmp_path):
    code, args = execute(tmp_path, MODES[0], skip=True, result=0, empty=True)
    assert code != 0, 'an empty configured deferred cohort cannot silently pass'
    assert args is None, 'invalid cohort configuration refuses before invoking the suite'


def test_invalid_driver_selection_refuses_before_execution(tmp_path):
    code, args = execute(tmp_path, 'invalid', skip=False, result=0)
    assert code != 0, 'invalid suite mode or partition refuses explicitly'
    assert args is None, 'invalid driver selection cannot execute an invented cohort'
