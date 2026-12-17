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


# ADR-0124 holds occupancies and CW wavelength, and requires a TOF calibration anchor.
# These are the affected directions in the archived FullProf runs.
CECOAL_HELD = {
    'cecoal.atom_site.Al3.occupancy': 'occupancy_fixed',
    'polaris.instrument.calib_d_to_tof_quadratic': 'calibration:no_anchor',
}
HELD_DIRECTIONS = {
    'pd-neut-cwl_cosio-d20': {
        'cosio.atom_site.O1.occupancy': 'occupancy_fixed',
        'cosio.atom_site.O2.occupancy': 'occupancy_fixed',
        'cosio.atom_site.O3.occupancy': 'occupancy_fixed',
    },
    'pd-neut-cwl_lab6-11b-echidna_tch-fcj': {
        'echidna.instrument.setup_wavelength': 'wavelength_held',
    },
    'pd-neut-cwl_lmo-echidna': {'lmo.atom_site.Li1.occupancy': 'occupancy_fixed'},
    'pd-neut-tof_cecoal-polaris': CECOAL_HELD,
    'pd-neut-tof_cecoal-polaris_chebyshev': CECOAL_HELD,
    # FullProf's Ho2BaCuO5 control file assigns a separate Dtt2 code to each bank.
    'pd-neut-tof_ho2bacuo5-wish': {
        f'wish_{bank}.instrument.calib_d_to_tof_quadratic': 'calibration:no_anchor'
        for bank in ('2_9', '3_8', '4_7', '5_6')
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
        wavelength = project.experiments['echidna'].instrument.setup_wavelength.value
        assert wavelength == pytest.approx(1.622536, rel=0, abs=1e-12), (
            'The standard fit must keep the FullProf ECH0030684 wavelength supplied by the input'
        )

    held = HELD_DIRECTIONS.get(case, {})
    reported_holds = {(row['path'], row['rule']) for row in report['held']}
    assert {
        (archived_path(project, name), rule) for name, rule in held.items()
    } <= reported_holds, 'Every FullProf direction held by ADR-0124 must have its named reason'
    assert report['n_free'] + len(held) == UNSCOPED_FULLPROF_COUNTS[case], (
        'The adopted fit and the documented held directions must account for the FullProf count'
    )
    reference_file = FULLPROF / case / 'reference.json'
    reference = (
        json.loads(reference_file.read_text(encoding='utf-8')) if reference_file.is_file() else {}
    )
    if 'parameter_codes' in reference:
        assert {row['name'] for row in report['parameters']} == {
            current_archive_name(name) for name in reference['parameter_codes'] if name not in held
        }, 'The unscoped standard fit must report the independently matched FullProf directions'
