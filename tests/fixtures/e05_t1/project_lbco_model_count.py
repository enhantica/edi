"""Project LBCO start-2 combined widths onto the frozen diffraction-lib model."""

import json
from pathlib import Path

from gemmi import cif

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CASE_ID = 'pd-neut-cwl_lbco-hrpt_start-2'


def main():
    cases = json.loads((HERE / 'cli.json').read_text())['cases']
    case = next(row for row in cases if row['id'] == CASE_ID)
    experiment = cif.read_file(str(ROOT / case['path'] / 'experiments/hrpt.edi')).sole_block()
    width_model = experiment.find_value('_peak_profile.width_model')
    if (
        width_model not in {None, 'combined'}
        or experiment.find_value('_instrument_file.name') is not None
        or list(experiment.find_values('_microstructure.structure_id'))
    ):
        raise ValueError('ADR-0143: LBCO start-2 must declare or imply combined widths')

    target = HERE / 'model_counts.json'
    document = json.loads(target.read_text())
    row = next(row for row in document['cases'] if row['id'] == CASE_ID)
    external_names = row['diffraction_lib_parameter_names']
    if (
        len(set(external_names)) != 44
        or len(external_names) != row['diffraction_lib_n_parameters']
    ):
        raise ValueError('LBCO start-2 requires the 44 distinct pinned diffraction-lib slots')
    row['n_parameters'] = len(external_names)
    row['parameter_names'] = external_names
    target.write_text(json.dumps(document, indent=2) + '\n')


if __name__ == '__main__':
    main()
