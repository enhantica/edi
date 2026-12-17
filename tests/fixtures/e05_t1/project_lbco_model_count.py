"""Project the LBCO start-2 phase slots onto the frozen diffraction-lib model."""

import json
from pathlib import Path

from gemmi import cif

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CASE_ID = 'pd-neut-cwl_lbco-hrpt_start-2'
PHASE_FIELDS = (
    'size_mixing',
    'strain_mixing',
    'size_gauss',
    'strain_gauss',
    'size_lorentz',
    'strain_lorentz',
)


def main():
    cases = json.loads((HERE / 'cli.json').read_text())['cases']
    case = next(row for row in cases if row['id'] == CASE_ID)
    experiment = cif.read_file(str(ROOT / case['path'] / 'experiments/hrpt.edi')).sole_block()
    if list(experiment.find_values('_microstructure.structure_id')) != ['lbco']:
        raise ValueError('LBCO start-2 must declare one phase microstructure row for lbco')

    target = HERE / 'model_counts.json'
    document = json.loads(target.read_text())
    row = next(row for row in document['cases'] if row['id'] == CASE_ID)
    external_names = row['diffraction_lib_parameter_names']
    if (
        len(set(external_names)) != 44
        or len(external_names) != row['diffraction_lib_n_parameters']
    ):
        raise ValueError('LBCO start-2 requires the 44 distinct pinned diffraction-lib slots')
    # The phase row supplies all six slots, including fields omitted at their defaults.
    names = external_names + [f'hrpt.microstructure.lbco.{field}' for field in PHASE_FIELDS]
    if len(set(names)) != len(names):
        raise ValueError('LBCO phase slots overlap the external model')
    row['n_parameters'] = len(names)
    row['parameter_names'] = names
    target.write_text(json.dumps(document, indent=2) + '\n')


if __name__ == '__main__':
    main()
