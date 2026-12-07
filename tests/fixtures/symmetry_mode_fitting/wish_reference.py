"""Read the independent WISH artifacts and stage their unmodified physical model."""

import json
import math
import re
import shutil
from pathlib import Path

import numpy as np

ROOT = Path(__file__).parent / 'wish'
FIXED_PROFILES = ROOT / 'fixed-per-bank'
BANKS = (5, 4, 3, 2)
AMPLITUDE_SCALE = math.sqrt(8)
PROFILE_RELATIVE_L2 = 0.01


def amplitudes():
    return json.loads((ROOT / 'amplitudes.json').read_text())


def profile(bank):
    rows = []
    path = FIXED_PROFILES / f'wish_0{BANKS.index(bank) + 1}.plt'
    for line in path.read_text().splitlines()[3:]:
        fields = line.split()
        if len(fields) != 5:
            break
        try:
            rows.append([float(value) for value in fields])
        except ValueError:
            break
    return np.asarray(rows)


def included_points(bank, grid):
    """Apply the independent PCR's TOF exclusions to a grid in microseconds."""
    pattern = BANKS.index(bank) + 1
    control = (ROOT / 'fixed/input.pcr').read_text()
    heading = f'! Excluded regions (LowT  HighT) for Pattern#  {pattern}\n'
    rows = control.split(heading, 1)[1].split('!', 1)[0].splitlines()
    regions = [tuple(map(float, row.split())) for row in rows if row.strip()]
    return ~np.logical_or.reduce([(low <= grid) & (grid <= high) for low, high in regions])


def magnetic_windows(bank):
    """Two separated low-angle odd-k peaks from FullProf's own indexed tick list."""
    data = profile(bank)
    included = data[included_points(bank, data[:, 0]), 0]
    path = FIXED_PROFILES / f'wish_0{BANKS.index(bank) + 1}.plt'
    pattern = r'^\s*([0-9.]+)\s+1\s+\(([^)]*)\)\s+\d+\s+1\s*$'
    candidates = set()
    for position, indices in re.findall(pattern, path.read_text(), re.MULTILINE):
        hkl = list(map(int, re.findall(r'[+-]?\d+', indices)))
        if len(hkl) != 3:
            message = 'Every FullProf magnetic-phase tick must have three Miller indices'
            raise ValueError(message)
        center = float(position)
        if hkl[1] % 2 and included[0] < center < included[-1]:
            candidates.add(center)
    selected = []
    for center in sorted(candidates, reverse=True):
        if all(abs(center - other) > 0.03 * other for other in selected):
            selected.append(center)
        if len(selected) == 2:
            break
    return [(center * 0.99, center * 1.01) for center in selected]


def stage_control(destination, *, fixed):
    """Keep every bank, nuisance parameter and special-reflection record intact."""
    destination.mkdir(parents=True)
    for source in (ROOT / 'source').iterdir():
        if source.suffix != '.pcr':
            shutil.copyfile(source, destination / source.name)
    control = ROOT / ('fixed/input.pcr' if fixed else 'fit/wish.pcr')
    target = destination / 'wish.pcr'
    text = control.read_text()
    if fixed:
        original = (ROOT / 'source/Ho2BaCuO5_1p5K_modes.pcr').read_text()
        marker = next(
            line[line.index('!Number of') :]
            for line in original.splitlines()
            if '!Number of' in line
        )
        text = re.sub(r'(?m)^0 !Number of varied parameters$', '0 ' + marker, text)
    target.write_text(text)
    return target


def effective_vectors():
    text = (ROOT / 'fit/wish.out').read_text()
    section = text.split('Effective (unitary) basis vectors', 1)[1]
    result = []
    for line in section.splitlines():
        fields = line.split()
        if len(fields) == 10 and fields[0].isdigit():
            result.append((int(fields[0]), fields[1], fields[2], list(map(float, fields[7:10]))))
        elif result and 'Amplitudes of Magnetic' in line:
            break
    return result


def amplitude_scales():
    """FullProf uses reference-cell lattice vectors; ISO uses unit physical columns."""
    lines = (ROOT / 'fixed/input.pcr').read_text().splitlines()
    reference = next(line.split()[1:4] for line in lines if line.startswith('reference_cell '))
    start = next(i for i, line in enumerate(lines) if line.startswith('!     a '))
    cell = list(map(float, lines[start + 1].split()[:3]))
    scales = []
    for number in range(1, 19):
        vector = next(row[3] for row in effective_vectors() if row[0] == number)
        axis = next(i for i, value in enumerate(vector) if value)
        scales.append(AMPLITUDE_SCALE * cell[axis] / float(reference[axis]))
    return np.asarray(scales)


def magnetic_input():
    """Transcribe the independent unitary basis into the cell-normalized ISO family."""
    control = (ROOT / 'fixed/input.pcr').read_text().splitlines()
    cell_marker = next(i for i, line in enumerate(control) if line.startswith('!     a '))
    cell = list(map(float, control[cell_marker + 1].split()))
    atom_marker = next(
        i for i, line in enumerate(control) if line.startswith('!Atom   Typ    Mag')
    )
    atoms = []
    for line in control[atom_marker + 1 :]:
        if line.startswith('! Polarisation Vectors'):
            break
        fields = line.split()
        if len(fields) == 11 and fields[0][0].isalpha():
            atoms.append((fields[0], fields[1], *map(float, fields[4:9])))
    text = 'data_wish_modes\n_edi.schema_version 3\n'
    for key, value in zip(
        ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma'),
        cell,
        strict=True,
    ):
        text += f'_cell.{key} {value:.17g}\n'
    text += """_parent_space_group.name_H-M_alt 'P n m a'
_parent_space_group.IT_number 62
_parent_space_group.transform_Pp_abc 'a,b,c;0,0,0'
_parent_space_group.child_transform_Pp_abc 'a,2b,c;0,2,0'
_parent_space_group.reference_setting standard
_parent_space_group.derived false
loop_
_parent_propagation_vector.id
_parent_propagation_vector.kxkykz
1 0,1/2,0
loop_
_space_group_symop_magn_operation.id
_space_group_symop_magn_operation.xyz
1 x,y,z,+1
2 -x+1/2,-y,z+1/2,-1
3 -x,-y+1/2,-z,-1
4 x+1/2,y+1/2,-z+1/2,+1
loop_
_space_group_symop_magn_centering.id
_space_group_symop_magn_centering.xyz
1 x,y,z,+1
loop_
_atom_site.id
_atom_site.type_symbol
_atom_site.wyckoff_letter
_atom_site.fract_x
_atom_site.fract_y
_atom_site.fract_z
_atom_site.occupancy
_atom_site.adp_iso
_atom_site.adp_type
"""
    for label, kind, x, y, z, biso, occupancy in atoms:
        element = {'JHO3': 'Ho', 'MCU2': 'Cu', 'BA': 'Ba', 'O': 'O'}[kind]
        text += (
            f'{label} {element} . {x:.17g} {y:.17g} {z:.17g} {occupancy:.17g} {biso:.17g} Biso\n'
        )
    return text + magnetic_family(cell, atoms)


def magnetic_family(cell, atoms):
    vectors = effective_vectors()
    targets = amplitudes()
    scales = amplitude_scales()
    moments = {label: np.zeros(3) for _, label, _, _ in vectors}
    for number, label, irrep, vector in vectors:
        moments[label] += (
            targets[f'A{number}_{irrep}']['value']
            * scales[number - 1]
            / AMPLITUDE_SCALE
            * np.asarray(vector)
        )
    labels = list(moments)
    text = 'loop_\n_atom_site_moment.label\n'
    text += ''.join(f'_atom_site_moment.crystalaxis_{a}\n' for a in 'xyz')
    for label, moment in moments.items():
        text += label + ' ' + ' '.join(f'{v:.17g}' for v in moment) + '\n'
    text += """loop_
_magnetic_form_factor.type_symbol
_magnetic_form_factor.ion
_magnetic_form_factor.j2_coefficient
Ho Ho3+ .6
Cu Cu2+ 0
_iso_magneticmode_number 18
loop_
_iso_magneticmode_ID
_iso_magneticmode_label
_iso_magneticmode_value
"""
    for number, value in enumerate(targets.values(), 1):
        _, site, irrep, _ = next(row for row in vectors if row[0] == number)
        k = '0,1/2,0' if irrep == 'mY1' else '0,0,0'
        parent_site = site.rsplit('_', 1)[0]
        label = f'Pnma[{k}]{irrep}(a)[{parent_site}:c:mag]m{number}(a)'
        text += f'{number} {label} {scales[number - 1] * value["value"]:.17g}\n'
    text += 'loop_\n_iso_magneticmodenorm_ID\n_iso_magneticmodenorm_value\n'
    for number in range(1, 19):
        vector = next(row[3] for row in vectors if row[0] == number)
        axis = next(i for i, value in enumerate(vector) if value)
        text += f'{number} {1 / (AMPLITUDE_SCALE * cell[axis]):.17g}\n'
    text += 'loop_\n_iso_deltamoment_ID\n_iso_deltamoment_label\n_iso_deltamoment_value\n'
    for row, (label, axis) in enumerate(
        ((label, axis) for label in labels for axis in range(3)), 1
    ):
        text += f'{row} {label}_dm{"xyz"[axis]} {moments[label][axis] / cell[axis]:.17g}\n'
    text += moment_formulas(atoms, moments)
    text += (
        'loop_\n_iso_magneticmodematrix_row\n_iso_magneticmodematrix_col\n'
        '_iso_magneticmodematrix_value\n'
    )
    for number, label, _, vector in vectors:
        for axis, value in enumerate(vector):
            if value:
                text += f'{labels.index(label) * 3 + axis + 1} {number} {value:g}\n'
    return text


def moment_formulas(atoms, moments):
    text = 'loop_\n_iso_moment_label\n_iso_moment_formula\n'
    for label, *_ in atoms:
        for axis in 'xyz':
            formula = f'0 + {label}_dm{axis}' if label in moments else '0'
            text += f'{label}_m{axis} "{formula}"\n'
    return text


if __name__ == '__main__':
    (ROOT / 'magnetic.edi').write_text(magnetic_input())
