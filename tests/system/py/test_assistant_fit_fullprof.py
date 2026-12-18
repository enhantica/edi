# SPDX-License-Identifier: BSD-3-Clause
"""FullProf comparisons for unscoped standard fits."""

import json

import pytest

from tests.fixtures.assistant_sequence.oracles import FULLPROF
from tests.system.py.test_assistant_fit_sequence import (
    archived_path,
    current_archive_name,
    load_case,
)

# FullProf counts from the corresponding knowledge/fitting/fullprof reference
# records, or from the original FullProf run cited in the example's PROVENANCE.md.
UNSCOPED_FULLPROF_COUNTS = {
    'pd-neut-cwl_cosio-d20': 42,
    'pd-neut-cwl_lab6-11b-echidna_tch-fcj': 17,
    'pd-neut-cwl_lmo-echidna': 24,
    'pd-neut-cwl_yalo3-al2o3-spodi': 56,
    'pd-neut-cwl_yap-spodi_3k': 56,
    'pd-neut-tof_cecoal-polaris': 32,
    'pd-neut-tof_cecoal-polaris_chebyshev': 32,
    'pd-neut-tof_ho2bacuo5-wish': 248,
}


# Only these independently freed directions cross the physical bounds in ADR-0124.
# Values come from the full-fit archives, never from a report being checked.
FULLPROF_HOLDS = {
    # fit.out:1075, direction 28 (Biso_Al1_ph1).
    'pd-neut-cwl_yalo3-al2o3-spodi': (
        'Al2O3.atom_site.Al1.adp_iso',
        'physical_check:adp_iso',
        -0.19099122,
    ),
    # full-fit.out:1115, direction 45 (Biso_Al1_ph2).
    'pd-neut-cwl_yap-spodi_3k': (
        'Al2O3.atom_site.Al1.adp_iso',
        'physical_check:adp_iso',
        -0.13590539,
    ),
    # reference.json:161-165, direction 25. Restore site occupancy with M/m = 8/4.
    'pd-neut-tof_cecoal-polaris': (
        'cecoal.atom_site.Al3.occupancy',
        'physical_check:occupancy',
        2 * 0.50988573,
    ),
    # full-fit.out:1825, direction 9, using the 4j site conversion in PROVENANCE.md.
    'pd-neut-tof_cecoal-polaris_chebyshev': (
        'cecoal.atom_site.Al3.occupancy',
        'physical_check:occupancy',
        2 * 0.51032865,
    ),
}

# FullProf frees Dtt2 in both Polaris fits and independently in all four WISH banks.
# The WISH control file records codes 581, 1281, 1791 and 2091 in pattern order.
QUADRATIC_DIRECTIONS = {
    'pd-neut-tof_cecoal-polaris': {'polaris.instrument.calib_d_to_tof_quadratic'},
    'pd-neut-tof_cecoal-polaris_chebyshev': {'polaris.instrument.calib_d_to_tof_quadratic'},
    'pd-neut-tof_ho2bacuo5-wish': {
        f'wish_{bank}.instrument.calib_d_to_tof_quadratic' for bank in ('2_9', '3_8', '4_7', '5_6')
    },
}

QUICK_CASES = (
    'pd-neut-cwl_cosio-d20',
    'pd-neut-cwl_lab6-11b-echidna_tch-fcj',
    'pd-neut-cwl_lmo-echidna',
)
SLOW_CASES = tuple(case for case in UNSCOPED_FULLPROF_COUNTS if case not in QUICK_CASES)


@pytest.mark.parametrize('case', QUICK_CASES)
def test_standard_fit_adopts_fullprof_parameter_population(case, tmp_path):
    check_fullprof_population(case, tmp_path)


def check_fullprof_population(case, tmp_path):
    project = load_case(tmp_path, case)
    report = project.fit_sequence()

    assert report['project_restored'] is False, (
        'The unscoped standard fit must adopt its result in the current project'
    )
    if case == 'pd-neut-cwl_cosio-d20':
        sites = {site.id: site.adp_iso.value for site in project.structures['cosio'].atom_sites}
        # FullProf fit.new gives the Biso values. Keep the example's existing
        # absolute bounds from the independent uncertainty comparison.
        assert (sites['Co1'], sites['Si']) == (
            pytest.approx(0.70667934, abs=0.2176346674),
            pytest.approx(0.67960662, abs=0.17782583972),
        ), 'CoSiO D20 must adopt both isotropic displacements within the FullProf bounds'
    if case == 'pd-neut-cwl_lab6-11b-echidna_tch-fcj':
        # ECH0030684 gives Lambda1 code 61. Use the existing FullProf catalogue bound.
        wavelengths = [
            row['value']
            for row in report['parameters']
            if row['name'] == 'echidna.instrument.setup_wavelength'
        ]
        assert wavelengths == [pytest.approx(1.622536, rel=0, abs=0.000176)], (
            'The standard fit must report Lambda1 as fitted within the FullProf reference bound'
        )

    credited = set()
    fitted = {row['name'] for row in report['parameters']}
    expected_holds = []
    hold = FULLPROF_HOLDS.get(case)
    if hold is not None:
        name, rule, reference_value = hold
        if rule == 'physical_check:adp_iso':
            assert reference_value < 0, 'FullProf must fit the named Biso below the zero bound'
        else:
            assert rule == 'physical_check:occupancy' and reference_value > 1, (
                'FullProf must fit the named site occupancy above full occupancy'
            )
        path = archived_path(project, name)
        expected_holds.append((path, rule))
        assert name not in fitted and all(row['path'] != path for row in report['parameters']), (
            'A credited FullProf direction must be held without contributing a fitted parameter'
        )
        credited.add(name)

    actual_holds = [(row['path'], row['rule']) for row in report['held']]
    assert actual_holds == expected_holds, (
        'The result must report each independently justified physical hold exactly once'
    )
    assert QUADRATIC_DIRECTIONS.get(case, set()) <= fitted, (
        'The FullProf-freed quadratic calibration directions must contribute as fitted parameters'
    )
    assert len(fitted) == len(report['parameters']) == report['n_free'], (
        'Each reported free parameter must identify a distinct fitted direction'
    )
    assert report['n_free'] + len(credited) == UNSCOPED_FULLPROF_COUNTS[case], (
        'Only fitted parameters and the independently justified holds count towards FullProf'
    )
    reference_file = FULLPROF / case / 'reference.json'
    reference = (
        json.loads(reference_file.read_text(encoding='utf-8')) if reference_file.is_file() else {}
    )
    if 'parameter_codes' in reference:
        assert fitted == {
            current_archive_name(name)
            for name in reference['parameter_codes']
            if name not in credited
        }, 'The unscoped standard fit must report the independently matched FullProf directions'
