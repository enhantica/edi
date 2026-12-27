"""Count the taurine model again from its saved declarations, now of six crystals."""

import json
from pathlib import Path

import gemmi

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CASE = 'sc-neut-tof_taurine-senju'
COMPONENTS = ('11', '22', '33', '12', '13', '23')


def names():
    project = ROOT / 'docs/user/cli' / CASE / 'project'
    structure = gemmi.cif.read_file(str(project / 'structures/taurine.edi')).sole_block()
    for field in ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma'):
        yield f'taurine.cell.{field}'
    sites = list(structure.find_values('_atom_site.id'))
    if list(structure.find_values('_atom_site_aniso.id')) != sites:
        raise ValueError('Every taurine site states its anisotropic displacement')
    for site in sites:
        for field in ('fract_x', 'fract_y', 'fract_z', 'occupancy'):
            yield f'taurine.atom_site.{site}.{field}'
        yield from (f'taurine.atom_site_aniso.{site}.adp_{ij}' for ij in COMPONENTS)
    for block in gemmi.cif.read_file(str(project / 'experiments/senju.edi')):
        for ij in COMPONENTS:
            if block.find_value(f'_extinction.coefficient_{ij}') is None:
                raise ValueError(f'{block.name} states no extinction coefficient {ij}')
            yield f'{block.name}.extinction.coefficient_{ij}'
        for phase in block.find_values('_linked_structure.structure_id'):
            yield f'{block.name}.linked_structure.{phase}.scale'


def main():
    target = HERE / 'model_counts.json'
    document = json.loads(target.read_text())
    counted = list(names())
    if len(counted) != len(set(counted)):
        raise ValueError('Duplicate model parameter identity')
    row = {
        'id': CASE,
        'n_parameters': len(counted),
        'parameter_names': counted,
        'experiments': sorted({name.split('.')[0] for name in counted} - {'taurine'}),
        'reference_projection': {
            'source_case': CASE,
            'rule': 'Gemmi reads the cell, the sites with six displacement components each and, '
            'for each crystal, its scale and six extinction coefficients.',
        },
    }
    document['cases'] = [row if old['id'] == CASE else old for old in document['cases']]
    target.write_text(json.dumps(document, indent=2) + '\n')
    print(f'{CASE}: {len(counted)} declared parameter slots')


if __name__ == '__main__':
    main()
