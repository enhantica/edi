"""Count the two magnetic CW models from their authored project declarations."""

import hashlib
import json

import gemmi

from tests.fixtures.e05_t1.append_wish_model_count import HERE, ROOT, structure_parameters

CASES = {
    'pd-neut-cwl_ceb6-d20': ('d20', 'line-segment', 'cylinder-lobanov'),
    'pd-neut-cwl_ho2banio5-d1b': ('pattern', 'polynomial', 'none'),
}


def experiment_parameters(path, background, absorption):
    bank = gemmi.cif.read_file(str(path)).sole_block()
    tags = ('_peak.type', '_background.type', '_absorption.type')
    expected = ['cwl-pseudo-voigt-berar-baldinozzi', background, absorption]
    if [bank.find_value(tag) for tag in tags] != expected:
        raise ValueError(f'Unexpected CW profile, background or absorption: {path}')
    prefix = bank.name + '.'
    for field in ('wavelength', 'twotheta_offset', 'sample_displacement', 'sample_transparency'):
        yield prefix + 'instrument.' + field
    for field in (
        'broad_gauss_u',
        'broad_gauss_v',
        'broad_gauss_w',
        'mixing_eta_0',
        'mixing_eta_1',
        'asym_beba_a0',
        'asym_beba_b0',
        'asym_beba_a1',
        'asym_beba_b1',
        'asym_beba_limit',
    ):
        yield prefix + 'peak.' + field
    yield from (
        prefix + 'linked_structure.' + phase + '.scale'
        for phase in bank.find_values('_linked_structure.structure_id')
    )
    if absorption == 'cylinder-lobanov':
        yield prefix + 'absorption.mu_r'
    field = 'intensity' if background == 'line-segment' else 'coef'
    yield from (
        prefix + 'background.' + row + '.' + field for row in bank.find_values('_background.id')
    )


def main():
    target = HERE / 'model_counts.json'
    document = json.loads(target.read_text())
    if set(CASES) & {row['id'] for row in document['cases']}:
        raise ValueError('Appending the magnetic CW counts cannot replace existing witnesses')
    for case, (bank, background, absorption) in CASES.items():
        project = ROOT / 'docs/user/cli' / case / 'project'
        bank_path = project / 'experiments' / f'{bank}.edi'
        structures = sorted((project / 'structures').glob('*.edi'))
        names = [name for structure in structures for name in structure_parameters(structure)]
        names.extend(experiment_parameters(bank_path, background, absorption))
        if len(structures) != 2 or len(names) != len(set(names)):
            raise ValueError(f'Expected two phases and unique model slots: {case}')
        document['cases'].append({
            'id': case,
            'n_parameters': len(names),
            'parameter_names': names,
            'experiments': [bank],
            'reference_projection': {
                'source_case': case,
                'rule': 'Parent and child, link scales, isotropic sites, moments and modes, '
                'Berar-Baldinozzi slots and declared background and absorption. The model count '
                'includes fixed slots. The disabled parent does not contribute to the pattern.',
                'input_sha256': {
                    path.relative_to(project).as_posix(): hashlib.sha256(
                        path.read_bytes()
                    ).hexdigest()
                    for path in sorted(project.rglob('*.edi'))
                },
            },
        })
        print(f'{case}: {len(names)} declared slots')
    target.write_text(json.dumps(document, indent=2) + '\n')


if __name__ == '__main__':
    main()
