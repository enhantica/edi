"""Apply later owner additions without rewriting the retained selection.

ADR-0080 and tutorial_cases/contract.json carry the 2026-11-08 TbTi simulation
and 2026-11-09 CoSiO4 HEIDI additions. The retained selection already includes
the magnetic 2.3 K and 213-frame scan adaptations; never apply those twice.
ADR-0048 lists PbSO4 as its joint fit only and the CeO2 round robin as one example.
"""

import json
from pathlib import Path

NIO_TYPE_IV = 'pd-neut-cwl_nio-d20_synthetic'
LAMN_3T2 = 'pd-neut-cwl_lamn-3t2'
SEPD_IKEDA_CARPENTER = 'pd-neut-tof_si-sepd_ikeda-carpenter'
LBCO_WEB = 'pd-neut-cwl_lbco-hrpt_web'
WISH_MODE_FIT = 'pd-neut-tof_ho2bacuo5-wish'
WISH_SERIES = 'pd-neut-tof_y2cugamn4o12-wish_scan-32p'
SYNTHETIC_WISH_SERIES = 'pd-neut-tof_ncaf-wish-5bank_synthetic-100p'
LE_BAIL_APP = 'pd-neut-cwl_lbco-hrpt_le-bail'
PAWLEY_APP = 'pd-xray-cwl_pbso4-lab_pawley'
SUCROSE_PAWLEY = 'pd-xray-cwl_sucrose-11bm'
HISTORICAL_APP_ONLY_IDS = (LE_BAIL_APP, PAWLEY_APP, WISH_SERIES)
APP_ONLY_IDS = (SUCROSE_PAWLEY, WISH_SERIES)
CERIA_ROUND_ROBIN = 'pd-xray-cwl_ceo2-round-robin'
CERIA_ROUND_ROBIN_SAMPLE = 'pd-xray-cwl_ceo2-round-robin_sample'
PBSO4_LAB = 'pd-xray-cwl_pbso4-lab'
CEB6 = 'pd-neut-cwl_ceb6-d20'
HO_NI = 'pd-neut-cwl_ho2banio5-d1b'
NEW_PROJECTS = (CEB6, HO_NI)
# Examples whose fit is compared with FullProf on a verification page, with no tutorial.
WITHOUT_TUTORIAL = (CEB6, WISH_MODE_FIT)


def current_cases():
    directory = Path(__file__).parent
    original = json.loads((directory / 'catalogue-selection.json').read_text())['cases']
    result = []
    for row in original:
        if row['id'] == PBSO4_LAB:
            continue
        result.append(row)
        if row['id'] == 'pd-neut-cwl_lbco_simulation':
            result.append({
                'id': 'sc-neut-cwl_tb2ti2o7-heidi_simulation',
                'group': 'Calculations without data',
            })
    result.append({'id': 'sc-neut-cwl_cosio-heidi', 'group': 'Single crystal'})
    declared = json.loads((directory.parent / 'tutorial_cases/contract.json').read_text())['cases']
    if [row['id'] for row in result] != declared or len(declared) != len(set(declared)):
        raise ValueError('The selection admits only the declared additions and the unlisted PbSO4')
    return result


def public_case_ids():
    result = [row['id'] for row in current_cases()]
    insert = result.index('pd-neut-cwl_cosio-d20_2k') + 1
    result[insert:insert] = [NIO_TYPE_IV, *NEW_PROJECTS, LAMN_3T2]
    result.insert(result.index('pd-neut-tof_ncaf-wish') + 1, WISH_MODE_FIT)
    # One case holds the standard and the sample (ADR-0048).
    result.insert(result.index('pd-xray-cwl_lam7o3-p021'), CERIA_ROUND_ROBIN)
    return result


def tutorial_case_ids():
    return [case for case in public_case_ids() if case not in WITHOUT_TUTORIAL]


def current_app_ids():
    cases = public_case_ids()
    cases.insert(cases.index(CERIA_ROUND_ROBIN), SUCROSE_PAWLEY)
    cases.insert(cases.index('pd-neut-cwl_cosio-d20_scan-213f') + 1, WISH_SERIES)
    return cases
