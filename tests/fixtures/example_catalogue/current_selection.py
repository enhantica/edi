"""Apply the two later owner additions without rewriting the retained selection.

ADR-0080 and tutorial_cases/contract.json carry the 2026-11-08 TbTi simulation
and 2026-11-09 CoSiO4 HEIDI additions. The retained selection already includes
the magnetic 2.3 K and 213-frame scan adaptations; never apply those twice.
"""

import json
from pathlib import Path

NIO_TYPE_IV = 'pd-neut-cwl_nio-d20_synthetic'
SEPD_IKEDA_CARPENTER = 'pd-neut-tof_si-sepd_ikeda-carpenter'
D20_LINKED_SCAN = 'pd-neut-cwl_cosio-d20_scan-linked'
LBCO_WEB = 'pd-neut-cwl_lbco-hrpt_web'
WISH_MODE_FIT = 'pd-neut-tof_ho2bacuo5-wish'
CERIA_ROUND_ROBIN = 'pd-xray-cwl_ceo2-round-robin'
CERIA_ROUND_ROBIN_SAMPLE = 'pd-xray-cwl_ceo2-round-robin_sample'
CEB6 = 'pd-neut-cwl_ceb6-d20'
HO_NI = 'pd-neut-cwl_ho2banio5-d1b'
HEXAFERRITE = 'pd-neut-tof-xray-cwl_srco2fe16o27-superhrpd'
NEW_PROJECTS = (CEB6, HO_NI)


def current_cases():
    directory = Path(__file__).parent
    original = json.loads((directory / 'catalogue-selection.json').read_text())['cases']
    result = []
    for row in original:
        result.append(row)
        if row['id'] == 'pd-neut-cwl_lbco_simulation':
            result.append({
                'id': 'sc-neut-cwl_tb2ti2o7-heidi_simulation',
                'group': 'Calculations without data',
            })
    result.append({'id': 'sc-neut-cwl_cosio-heidi', 'group': 'Single crystal'})
    declared = json.loads((directory.parent / 'tutorial_cases/contract.json').read_text())['cases']
    if [row['id'] for row in result] != declared or len(declared) != len(set(declared)):
        raise ValueError('The historical selection admits only the two declared owner additions')
    return result


def public_case_ids():
    result = [row['id'] for row in current_cases()]
    result.insert(result.index('pd-neut-cwl_cosio-d20_2k') + 1, NIO_TYPE_IV)
    after_nio = result.index(NIO_TYPE_IV) + 1
    result[after_nio:after_nio] = NEW_PROJECTS
    result.insert(result.index('pd-neut-tof_si-sepd') + 1, SEPD_IKEDA_CARPENTER)
    result.insert(result.index('pd-neut-cwl_cosio-d20_scan-213f') + 1, D20_LINKED_SCAN)
    result.insert(result.index('pd-neut-tof_ncaf-wish') + 1, WISH_MODE_FIT)
    # The split in 2d1e12f78 gives the calibration and sample consecutive public cases.
    ceria_start = result.index('pd-xray-cwl_pbso4-lab') + 1
    result[ceria_start:ceria_start] = [CERIA_ROUND_ROBIN, CERIA_ROUND_ROBIN_SAMPLE]
    return result
