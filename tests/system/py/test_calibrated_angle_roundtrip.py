"""Saved X-ray calibration distinguishes an omitted value from an explicit zero."""

import re
import shutil
from pathlib import Path

import edi
import pytest

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = ROOT / 'tests/fixtures/projects/pd-xray-cwl_ceo2-round-robin_sample/project'
TERM = '_instrument.setup_monochromator_twotheta'
SCALAR = re.compile(rf'^{re.escape(TERM)}[ \t]+([^\n]+)$', re.MULTILINE)
LISTED = re.compile(rf'^"{re.escape(TERM)}"[ \t]+([^\n]+)$', re.MULTILINE)


@pytest.mark.parametrize('authored', ['omitted', 'explicit-zero'])
def test_calibrated_angle_survives_the_python_save_and_reopen(tmp_path, authored):
    source = shutil.copytree(FIXTURE, tmp_path / 'project')
    experiment = source / 'experiments/sample.edi'
    original = experiment.read_text(encoding='utf-8')
    instrument_record = LISTED.search(original)
    assert instrument_record, 'The fixture records an independent calibrated value for the term'
    expected = float(instrument_record[1]) if authored == 'omitted' else 0
    replacement = '' if authored == 'omitted' else f'{TERM} 0'
    changed, writes = SCALAR.subn(replacement, original, count=1)
    assert writes == 1, 'The witness changes exactly the calibrated scalar, leaving its record'
    experiment.write_text(changed, encoding='utf-8')

    for _ in range(2):
        edi.Project.load(source).save()
        observed = SCALAR.search(experiment.read_text(encoding='utf-8'))
        assert observed and float(observed[1].split('(')[0]) == float(f'{expected:.6g}'), (
            'Save and reopen preserve the instrument-listed value for a missing scalar '
            'and preserve zero for an expressly zero scalar'
        )
