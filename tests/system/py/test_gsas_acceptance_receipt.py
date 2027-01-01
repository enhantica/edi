"""Check the evidence for the expanded GSAS-II export cases."""

import hashlib
import json
import math
import re
from pathlib import Path

import pytest

from tests.fixtures.project_exports import gsas_acceptance, powder, surface

ROOT = Path(__file__).resolve().parents[3]
CASES = {
    'two-tof': (2, ['salt'], [1301, 1301]),
    'segments': (1, ['salt'], [2001]),
    'magnetic': (2, ['magnetic', 'salt'], [2001, 2001]),
    'mixed-widths': (1, ['salt', 'second'], [2001]),
    # At 0.05 degrees per point, 12 through 90 contributes 1561 points; 30 through 31 removes 21.
    'xray': (1, ['salt'], [1561 - 21]),
    'xray-geometry': (1, ['salt'], [1561 - 21]),
}
HASH = re.compile(r'[0-9a-f]{64}')


def test_gsas_expanded_receipt_has_every_independent_check():
    driver = Path(gsas_acceptance.__file__)
    receipt = json.loads(driver.with_name('gsas_acceptance.json').read_text())
    lock = ROOT / 'tools/deps/gsas-ii/pixi.lock'
    assert receipt['lock_sha256'] == hashlib.sha256(lock.read_bytes()).hexdigest(), (
        'The target calculations use the current pinned GSAS-II environment'
    )
    assert receipt['gsas_ii'] == '46b3d7b541d344f9506848c37b35737b1a87ddac', (
        'The recipe and receipt use the approved GSAS-II revision'
    )
    assert receipt['driver_sha256'] == hashlib.sha256(driver.read_bytes()).hexdigest(), (
        'The evidence was recorded by this version of the independent job definitions'
    )
    assert all(re.fullmatch(r'[0-9a-f]{7,40}', receipt[key]) for key in ('edi', 'crysta')), (
        'The receipt identifies both source revisions used for the native calculations'
    )
    assert receipt['cycles'] == 0, 'Neither engine is compared after adjusting its parameters'
    assert (receipt['same_job_limit'], receipt['conversion_limit']) == (1e-4, 0.01), (
        'The receipt uses the originally approved numerical bounds'
    )
    assert not receipt['errors'], 'Every independently authored target job reached its checks'
    rows = {row['case']: row for row in receipt['cases']}
    assert len(rows) == len(receipt['cases']) and rows.keys() == CASES.keys(), (
        'Every required case appears exactly once, including the geometry diagnostic'
    )
    for name, (bank_count, phase_roles, points) in CASES.items():
        row = rows[name]
        assert row['phase_roles'] == phase_roles, 'Each case records its designed phase roles'
        assert row['field_comparison_pass'], (
            'Every case passed the independent target-reader fields'
        )
        assert len(row['banks']) == bank_count, 'Each measured bank has its own receipt'
        for key in (
            'edi_binding_sha256',
            'hand_sha256',
            'emitted_input_sha256',
            'export_notes_sha256',
        ):
            assert HASH.fullmatch(row[key]), (
                'Each emitted and independently authored job is traceable'
            )
        for bank, expected_count in zip(row['banks'], points, strict=True):
            check_bank_receipt(bank, expected_count, geometry=name == 'xray-geometry')
    assert rows['two-tof']['free_directions'] and rows['segments']['free_directions'], (
        'The two free fixtures also prove the inter-bank and atomic tie directions'
    )


def check_bank_receipt(bank, expected_count, *, geometry):
    assert bank['fitted_points'] == expected_count, (
        'The comparison uses every designed fitted point, including both mask endpoints'
    )
    for key in (
        'x_sha256',
        'fitted_x_sha256',
        'hand_ycalc_sha256',
        'hand_background_sha256',
        'emitted_ycalc_sha256',
        'native_ycalc_sha256',
        'native_background_sha256',
    ):
        assert HASH.fullmatch(bank[key]), (
            'The receipt includes the input grid and calculated curves'
        )
    assert bank['same_job_pass'] and 0 <= bank['same_job_max_over_peak'] <= 1e-4, (
        'The emitted and independently authored GSAS-II jobs agree within the approved bound'
    )
    rms = bank['native_rms_over_peak']
    area = bank['native_net_area_relative_error']
    assert all(math.isfinite(value) and value >= 0 for value in (rms, area)), (
        'Every bank has finite native RMS and background-subtracted area measurements'
    )
    assert math.isfinite(bank['hand_peak']) and bank['hand_peak'] > 0, (
        'A finite positive peak is the denominator of the profile comparison'
    )
    assert bank['conversion_gated'] is not geometry, (
        'The run with FCJ, zero and displacement records differences without gating them'
    )
    if geometry:
        assert bank['conversion_pass'] is None, 'The geometry diagnostic has no conversion verdict'
    else:
        assert bank['conversion_pass'] and rms <= 0.01 and area <= 0.01, (
            'The hand-written GSAS-II job agrees with the native model at the original bounds'
        )


@pytest.mark.parametrize(
    ('case', 'conversion'),
    [
        ('segments', ('line-segment', 'fixed background pattern', 'chebyshev')),
        pytest.param(
            'magnetic',
            ('nuclear phase', 'magnetic phase', 'equivalences'),
            marks=pytest.mark.live_examples('The recorded GSAS-II job reads this example.'),
        ),
        ('xray-geometry', ('centidegree', 'cell volume')),
    ],
)
def test_gsas_export_notes_cover_conversions_differences_and_limits(tmp_path, case, conversion):
    source = gsas_acceptance.native_project(tmp_path / 'source', case)
    if case == 'segments':
        second = powder.experiment_text('neutron', 'bank2', background='1 0 20')
        (source / 'experiments/bank2.edi').write_text(second)
    project = surface.export(source, tmp_path / 'copy', 'GSAS-II', 'project.gpx', fixed=True)
    text = project.with_name('export_notes.txt').read_text().casefold()
    _, _, converted = text.partition('converted:')
    converted, _, differences = converted.partition('calculated differently in gsas-ii:')
    differences, _, unchecked = differences.partition('not checked:')
    assert all(term in converted for term in conversion), (
        'The conversion section names the choices exercised by this project'
    )
    assert all(
        term in differences for term in ('fcj', 'zero shift', 'displacement', 'scattering')
    ), 'The differences section identifies the target profile and scattering conventions'
    assert '46b3d7b5' in unchecked and 'calculate' in unchecked, (
        'The limitations identify the checked GSAS-II revision and the need to run the written job'
    )
