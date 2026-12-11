"""Count the declared WISH model from the FullProf project's saved inputs."""

import hashlib
import json
import subprocess
from pathlib import Path

import gemmi

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]
CASE = 'pd-neut-tof_ho2bacuo5-wish'
PROJECT = ROOT / 'docs/user/cli' / CASE / 'project'
HISTORICAL_SOURCE = 'ad39dc8e14977c29e75ab3bef318dad15d5e7c2d'
BANKS = ['wish_2_9', 'wish_3_8', 'wish_4_7', 'wish_5_6']

CELL = ['length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma']
SITE = ['fract_x', 'fract_y', 'fract_z', 'occupancy', 'adp_iso']
PROFILE = [
    'rise_alpha_0',
    'rise_alpha_1',
    'decay_beta_0',
    'decay_beta_1',
    *(f'broad_gauss_sigma_{order}' for order in range(3)),
    'broad_gauss_size',
    'broad_gauss_strain',
    *(f'broad_lorentz_gamma_{order}' for order in range(3)),
    'broad_lorentz_size',
    'broad_lorentz_strain',
]
CALIBRATION = [
    f'calib_d_to_tof_{field}' for field in ('offset', 'linear', 'quadratic', 'reciprocal')
]
SPECIAL = ['broad_gauss_sigma_0', 'broad_lorentz_gamma_0', 'calib_d_to_tof_offset']


def archived_input(path):
    return subprocess.check_output([
        'git',
        '-C',
        str(ROOT),
        'show',
        f'{HISTORICAL_SOURCE}:{path.relative_to(ROOT).as_posix()}',
    ])


def structure_parameters(path):
    block = gemmi.cif.read_string(archived_input(path).decode()).sole_block()
    yield from (f'{block.name}.cell.{field}' for field in CELL)
    for site, kind in block.find(['_atom_site.id', '_atom_site.adp_type']):
        if kind != 'Biso':
            raise ValueError(f'The WISH projection requires isotropic sites: {path}')
        yield from (f'{block.name}.atom_site.{site}.{field}' for field in SITE)
    if list(block.find_values('_atom_site_moment.spherical_form')):
        raise ValueError('The WISH moment slots are declared by crystal-axis components')
    for site in block.find_values('_atom_site_moment.label'):
        yield from (f'{block.name}.atom_site_moment.{site}.crystalaxis_{axis}' for axis in 'xyz')
    for ion in block.find_values('_magnetic_form_factor.type_symbol'):
        yield from (
            f'{block.name}.magnetic_form_factor.{ion}.j{order}_coefficient' for order in (2, 4, 6)
        )
    for family in ('magnetic', 'displacive'):
        yield from (
            f'{block.name}.iso_{family}mode.{mode}.value'
            for mode in block.find_values(f'_iso_{family}mode_ID')
        )


def bank_parameters(path):
    block = gemmi.cif.read_string(archived_input(path).decode()).sole_block()
    if [
        block.find_value(tag) for tag in ('_peak.type', '_absorption.type', '_background.type')
    ] != [
        'tof-jorgensen-von-dreele',
        'cylinder',
        'line-segment',
    ]:
        raise ValueError(
            f'The WISH projection requires the declared JvD, cylinder and lines: {path}'
        )
    yield from (f'{block.name}.peak.{field}' for field in PROFILE)
    yield from (f'{block.name}.instrument.{field}' for field in CALIBRATION)
    yield f'{block.name}.absorption.abscor1'
    for phase, extinction in block.find([
        '_linked_structure.structure_id',
        '_linked_structure.extinction',
    ]):
        yield f'{block.name}.linked_structure.{phase}.scale'
        if extinction not in {'.', '?'}:
            yield f'{block.name}.linked_structure.{phase}.extinction'
    yield from (
        f'{block.name}.background.{row}.intensity' for row in block.find_values('_background.id')
    )
    for index, _ in enumerate(block.find_values('_special_reflection.index_h'), 1):
        yield from (f'{block.name}.special_reflection.{index}.{field}' for field in SPECIAL)


def main():
    target = HERE / 'model_counts.json'
    document = json.loads(target.read_text())
    if any(row['id'] == CASE for row in document['cases']):
        raise ValueError('Appending the WISH count cannot replace an existing witness')
    sources = (
        subprocess
        .check_output([
            'git',
            '-C',
            str(ROOT),
            'ls-tree',
            '-r',
            '--name-only',
            HISTORICAL_SOURCE,
            '--',
            PROJECT.relative_to(ROOT).as_posix(),
        ])
        .decode()
        .splitlines()
    )
    files = sorted(ROOT / path for path in sources if path.endswith('.edi'))
    structures = [path for path in files if path.parent.name == 'structures']
    banks = [path for path in files if path.parent.name == 'experiments']
    if [path.stem for path in structures] != ['Ho2BaCuO5', 'Ho2O3'] or [
        path.stem for path in banks
    ] != BANKS:
        raise ValueError('The independent WISH input includes both phases and four banks')
    names = [name for path in structures for name in structure_parameters(path)]
    names.extend(name for path in banks for name in bank_parameters(path))
    if len(names) != len(set(names)):
        raise ValueError('Every declared WISH model slot needs a unique identity')
    document['cases'].append({
        'id': CASE,
        'n_parameters': len(names),
        'parameter_names': names,
        'experiments': BANKS,
        'reference_projection': {
            'source_case': CASE,
            'rule': 'FullProf WISH saved topology and frozen diffraction-lib nuclear/TOF model.'
            ' Includes fixed and dependent fields, crystal-axis moments, magnetic form-factor'
            ' coefficients, both declared mode families, cylinder ABSCOR1, populated link'
            ' extinction and all three coefficients of each special reflection.'
            ' Bank angles and background positions are coordinates.',
            'input_sha256': {
                path.relative_to(PROJECT).as_posix(): hashlib.sha256(
                    archived_input(path)
                ).hexdigest()
                for path in files
            },
        },
    })
    target.write_text(json.dumps(document, indent=2) + '\n')
    print(f'Appended WISH model count: {len(names)} declared slots')


if __name__ == '__main__':
    main()
