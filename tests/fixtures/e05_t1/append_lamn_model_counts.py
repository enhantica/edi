"""Count the LaMnO3 fit model slots from the authored FullProf project inputs."""

import hashlib
import json
from itertools import starmap
from pathlib import Path

import gemmi

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CASES = {
    'pd-neut-cwl_lamn-3t2': 'cwl_tch_pseudo_voigt',
    'pd-neut-tof_lamn-pol-str': 'tof_jorgensen_von_dreele',
}
CELL = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
SITE = ('fract_x', 'fract_y', 'fract_z', 'occupancy', 'adp_iso')
STEPHENS = {'S400', 'S040', 'S004', 'S220', 'S202', 'S022'}


def count_case(case, profile):
    project = ROOT / 'docs/user/cli' / case / 'project'
    structure_path = project / 'structures/LaMnO3.edi'
    experiment_path = project / 'experiments/pattern.edi'
    structure = gemmi.cif.read_file(str(structure_path)).sole_block()
    experiment = gemmi.cif.read_file(str(experiment_path)).sole_block()
    if experiment.find_value('_peak_profile.function') != profile:
        raise ValueError(f'{case} must retain its authored instrument function')
    if experiment.find_value('_background.type') != 'polynomial':
        raise ValueError(f'{case} must retain its polynomial background')
    phase = structure.name
    sites = list(structure.find(['_atom_site.id', '_atom_site.adp_type']))
    if {site[0] for site in sites} != {'La', 'Mn', 'O1', 'O2'} or any(
        site[1] != 'Biso' for site in sites
    ):
        raise ValueError(f'{case} requires the four authored isotropic LaMnO3 sites')
    if list(experiment.find_values('_linked_structure.structure_id')) != [phase]:
        raise ValueError(f'{case} must retain the sole LaMnO3 link')
    terms = list(experiment.find_values('_microstructure_strain_coefficient.basis_label'))
    if len(terms) != len(STEPHENS) or set(terms) != STEPHENS:
        raise ValueError(f'{case} must retain the orthorhombic Stephens invariant terms')
    width_slots = [
        item.pair[0].removeprefix('_')
        for item in experiment
        if item.pair and item.pair[0].startswith('_instrument_profile.')
    ]
    bank = experiment.name
    if profile == 'cwl_tch_pseudo_voigt':
        # The frozen external neutron CW model includes fixed displacement and transparency.
        instrument = (
            'setup_wavelength',
            'calib_twotheta_offset',
            'calib_sample_displacement',
            'calib_sample_transparency',
        )
        sample_size = ('size_gauss', 'size_lorentz')
        absorption = []
    else:
        instrument = tuple(
            f'calib_d_to_tof_{field}' for field in ('offset', 'linear', 'quadratic', 'reciprocal')
        )
        sample_size = ()
        absorption = [f'{bank}.absorption.abscor1']
    names = [
        *(f'{phase}.cell.{field}' for field in CELL),
        *(f'{phase}.atom_site.{site[0]}.{field}' for site in sites for field in SITE),
        *(f'{bank}.instrument.{field}' for field in instrument),
        *(f'{bank}.{field}' for field in width_slots),
        *absorption,
        f'{bank}.linked_structure.{phase}.scale',
        *(f'{bank}.background.{row}.coef' for row in experiment.find_values('_background.id')),
        *(f'{bank}.microstructure.{phase}.{field}' for field in (*sample_size, 'strain_mixing')),
        *(f'{bank}.microstructure_strain_coefficient.{phase}.{term}.value' for term in terms),
    ]
    if len(names) != len(set(names)):
        raise ValueError(f'{case} contains repeated model slots')
    return {
        'id': case,
        'n_parameters': len(names),
        'parameter_names': names,
        'experiments': [bank],
        'reference_projection': {
            'source_case': case,
            'rule': 'FullProf input topology and frozen neutron powder model slots. Fixed cell, '
            'site and calibration slots count. Bank angle and background order are coordinates. '
            'An active isotropic size contributes its two widths. Orthorhombic Stephens strain '
            'contributes its six invariant coefficients and mixing.',
            'input_sha256': {
                path.relative_to(project).as_posix(): hashlib.sha256(path.read_bytes()).hexdigest()
                for path in (structure_path, experiment_path)
            },
        },
    }


def main():
    target = HERE / 'model_counts.json'
    document = json.loads(target.read_text())
    if CASES.keys() & {row['id'] for row in document['cases']}:
        raise ValueError('Appending the LaMnO3 counts cannot replace a witness')
    document['cases'].extend(starmap(count_case, CASES.items()))
    target.write_text(json.dumps(document, indent=2) + '\n')


if __name__ == '__main__':
    main()
