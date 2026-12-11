"""Count the two Ceria fit models from their saved declarations with Gemmi."""

import hashlib
import json
from pathlib import Path

import gemmi

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CASES = {
    'pd-xray-cwl_ceo2-round-robin': ('standard', 'sample'),
    'pd-xray-cwl_ceo2-round-robin_sample': ('sample',),
}
CELL_FIELDS = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
SITE_FIELDS = ('fract_x', 'fract_y', 'fract_z', 'occupancy', 'adp_iso')
INSTRUMENT_FIELDS = (
    'calib_twotheta_offset',
    'setup_wavelength',
    'calib_sample_displacement',
    'calib_sample_transparency',
    'setup_polarization_coefficient',
    'setup_monochromator_twotheta',
    'setup_wavelength_2',
    'setup_wavelength_2_to_1_ratio',
)
TCH_FIELDS = (
    'broad_gauss_u',
    'broad_gauss_v',
    'broad_gauss_w',
    'broad_lorentz_x',
    'broad_lorentz_y',
)
TCH_TRAILING_FIELDS = (
    'broad_gauss_size',
    'broad_gauss_strain',
    'broad_lorentz_size',
    'broad_lorentz_strain',
    'broad_lorentz_z',
)


def read_block(path):
    return gemmi.cif.read_file(str(path)).sole_block()


def structure_parameters(path):
    block = read_block(path)
    yield from (f'{block.name}.cell.{field}' for field in CELL_FIELDS)
    for site, kind in block.find(['_atom_site.id', '_atom_site.adp_type']):
        if kind != 'Biso':
            raise ValueError(f'Ceria count requires isotropic sites: {path}')
        yield from (f'{block.name}.atom_site.{site}.{field}' for field in SITE_FIELDS)


def experiment_parameters(block):
    if (
        gemmi.cif.as_string(block.find_value('_experiment_type.beam_mode'))
        != 'constant wavelength'
        or gemmi.cif.as_string(block.find_value('_experiment_type.radiation_probe')) != 'xray'
        or block.find_value('_peak.type') != 'cwl-tch-pseudo-voigt'
        or block.find_value('_background.type') != 'chebyshev'
        or block.find_value('_absorption.type') != 'none'
    ):
        raise ValueError(f'Unexpected model declarations for {block.name}')
    yield from (f'{block.name}.instrument.{field}' for field in INSTRUMENT_FIELDS)
    yield from (f'{block.name}.peak.{field}' for field in TCH_FIELDS)
    # ADR-0129 keeps the four sample-width slots and Z together when declared.
    if any(block.find_value(f'_peak.{field}') for field in TCH_TRAILING_FIELDS):
        yield from (f'{block.name}.peak.{field}' for field in TCH_TRAILING_FIELDS)
    yield from (
        f'{block.name}.background.{row}.coef' for row in block.find_values('_background.id')
    )
    yield from (
        f'{block.name}.linked_structure.{phase}.scale'
        for phase in block.find_values('_linked_structure.structure_id')
    )


def main():
    target = HERE / 'model_counts.json'
    document = json.loads(target.read_text())
    if set(CASES) & {row['id'] for row in document['cases']}:
        raise ValueError('Appending the Ceria counts cannot replace existing witnesses')
    cli = {row['id']: row for row in json.loads((HERE / 'cli.json').read_text())['cases']}
    for case, experiments in CASES.items():
        project = ROOT / cli[case]['path']
        for relative, expected in cli[case]['inputs_sha256'].items():
            if hashlib.sha256((project / relative).read_bytes()).hexdigest() != expected:
                raise ValueError(f'Ceria count and CLI inputs differ: {case}/{relative}')
        banks = [read_block(project / 'experiments' / f'{name}.edi') for name in experiments]
        phases = sorted({
            phase for bank in banks for phase in bank.find_values('_linked_structure.structure_id')
        })
        names = [
            name
            for phase in phases
            for name in structure_parameters(project / 'structures' / f'{phase}.edi')
        ]
        names.extend(name for bank in banks for name in experiment_parameters(bank))
        if len(names) != len(set(names)):
            raise ValueError(f'Duplicate model parameter identity: {case}')
        document['cases'].append({
            'id': case,
            'n_parameters': len(names),
            'parameter_names': names,
            'experiments': list(experiments),
            'reference_projection': {
                'source_case': case,
                'rule': 'Gemmi reads the saved cell, Biso sites, phase scale links and Chebyshev '
                'rows. Each X-ray CW bank has eight instrument slots and five TCH widths. '
                'ADR-0129 adds four sample-width slots and Z wherever those fields are declared. '
                'Lock preserves instrument slots in the count.',
                'input_sha256': cli[case]['inputs_sha256'],
            },
        })
        print(f'{case}: {len(names)} declared parameter slots')
    target.write_text(json.dumps(document, indent=2) + '\n')


if __name__ == '__main__':
    main()
