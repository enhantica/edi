# SPDX-License-Identifier: BSD-3-Clause
"""The reflections of the magnetic structures a symmetry analysis adds.

A child with undisplaced atoms scatters like its parent, whatever axes its group's standard setting
has. The references are direct sums over the atoms of the whole cell: the parent's atoms are
written out below, and a moment is carried to the other atoms by the child's operations.
"""

from __future__ import annotations

import itertools
import re
import subprocess
import sys
from pathlib import Path

import edi
import numpy as np
import pytest

# Bound coherent scattering lengths, 10^-12 cm (Rauch and Waschkowski, Neutron Data Booklet, 2003).
LENGTH = {'La': 0.824, 'Ba': 0.507, 'Co': 0.249, 'O': 0.5805, 'Si': 0.41507, 'Te': 0.568}
LENGTH |= {'Mn': -0.375, 'Ni': 1.03}
# <j0> of the 2+ ions: A, a, B, b, C, c, D (International Tables C, table 4.4.5.2).
J0 = {
    'Co': (0.4332, 14.355, 0.5857, 4.608, -0.0382, 0.134, 0.0179),
    'Mn': (0.4220, 17.684, 0.5948, 6.005, 0.0043, -0.609, -0.0219),
    'Ni': (0.0163, 35.883, 0.3916, 13.223, 0.6052, 4.339, -0.0133),
}
MAGNETIC_LENGTH = 0.26954  # of one Bohr magneton, 10^-12 cm
BISO = 0.5
D_MIN = 1.2

PNMA = (
    'x,y,z',
    '-x+1/2,-y,z+1/2',
    '-x,y+1/2,-z',
    'x+1/2,-y+1/2,-z+1/2',
    '-x,-y,-z',
    'x+1/2,y,-z+1/2',
    'x,-y+1/2,z',
    '-x+1/2,y+1/2,z+1/2',
)
P63MMC_SITES = ('x,y,z', '-x,-y,z+1/2')  # enough for 2a and 2c
FACES = ('x,y,z', 'x,y+1/2,z+1/2', 'x+1/2,y,z+1/2', 'x+1/2,y+1/2,z')
AXES = ('x,y,z', 'z,x,y', 'y,z,x')

# The group, its code, the cell, the sites (symbol, position, letter, occupancy), the operations
# that fill the cell with them, and the magnetic element.
PARENTS = {
    'lbco': (
        ('P m -3 m', '1', (3.88, 3.88, 3.88, 90, 90, 90)),
        {
            'La': ('La', (0, 0, 0), 'a', 0.5),
            'Ba': ('Ba', (0, 0, 0), 'a', 0.5),
            'Co': ('Co', (0.5, 0.5, 0.5), 'b', 1),
            'O': ('O', (0, 0.5, 0.5), 'c', 1),
        },
        AXES,
        'Co',
    ),
    'cosio': (
        ('P n m a', 'abc', (10.3, 6.0, 4.8, 90, 90, 90)),
        {
            'Co1': ('Co', (0, 0, 0), 'a', 1),
            'Co2': ('Co', (0.28, 0.25, 0.98), 'c', 1),
            'Si': ('Si', (0.09, 0.25, 0.43), 'c', 1),
            'O1': ('O', (0.09, 0.25, 0.77), 'c', 1),
            'O2': ('O', (0.45, 0.25, 0.22), 'c', 1),
            'O3': ('O', (0.16, 0.03, 0.28), 'd', 1),
        },
        PNMA,
        'Co',
    ),
    'mnte': (
        ('P 63/m m c', 'h', (4.148, 4.148, 6.711, 90, 90, 120)),
        {'Mn': ('Mn', (0, 0, 0), 'a', 1), 'Te': ('Te', ('1/3', '2/3', 0.25), 'c', 1)},
        P63MMC_SITES,
        'Mn',
    ),
    'nio': (
        ('F m -3 m', '1', (4.177, 4.177, 4.177, 90, 90, 90)),
        {'Ni': ('Ni', (0, 0, 0), 'a', 1), 'O': ('O', (0.5, 0.5, 0.5), 'b', 1)},
        FACES,
        'Ni',
    ),
}


def _number(value: object) -> float:
    top, _, bottom = str(value).partition('/')
    return float(top) / float(bottom or 1)


def _operation(text: str) -> tuple[np.ndarray, np.ndarray]:
    rotation, translation = np.zeros((3, 3)), np.zeros(3)
    for row, part in enumerate(text.replace(' ', '').split(',')[:3]):
        for sign, factor, axis in re.findall(r'([+-]?)([\d./]*)([xyz]?)', part):
            if not (factor or axis):
                continue
            value = (-1 if sign == '-' else 1) * _number(factor or 1)
            if axis:
                rotation[row, 'xyz'.index(axis)] += value
            else:
                translation[row] += value
    return rotation, translation


def _write(root: Path, name: str) -> Path:
    (group, code, cell), sites, _, _ = PARENTS[name]
    for folder in ('structures', 'experiments', 'analysis'):
        (root / folder).mkdir(parents=True)
    (root / 'project.edi').write_text('_edi.schema_version 3\n')
    (root / 'analysis/analysis.edi').write_text('_edi.schema_version 3\n')
    labels = ('length_a', 'length_b', 'length_c', 'angle_alpha', 'angle_beta', 'angle_gamma')
    lines = [f'data_{name}', '_edi.schema_version 3']
    lines += [f'_cell.{label} {value}' for label, value in zip(labels, cell, strict=True)]
    lines += [
        f'_space_group.name_h_m "{group}"',
        f'_space_group.coord_system_code {code}',
        'loop_',
    ]
    columns = 'id type_symbol fract_x fract_y fract_z wyckoff_letter occupancy adp_iso adp_type'
    lines += [f'_atom_site.{column}' for column in columns.split()]
    for label, (symbol, position, letter, occupancy) in sites.items():
        x, y, z = (repr(_number(value)) for value in position)
        lines.append(f'{label} {symbol} {x} {y} {z} {letter} {occupancy} {BISO} Biso')
    (root / f'structures/{name}.edi').write_text('\n'.join(lines) + '\n')
    (root / 'experiments/scan.edi').write_text(
        f"""data_scan
_edi.schema_version 3
_experiment_type.sample_form powder
_experiment_type.beam_mode "constant wavelength"
_experiment_type.radiation_probe neutron
_experiment_type.scattering_type bragg
_instrument.setup_wavelength 1.494
_instrument.calib_twotheta_offset 0
_peak.type cwl-tch-pseudo-voigt
_peak.broad_gauss_u 0.1
_peak.broad_gauss_v -0.1
_peak.broad_gauss_w 0.1
_peak.broad_lorentz_x 0
_peak.broad_lorentz_y 0.1
_peak.cutoff_fwhm 30
_peak_profile.width_model separate
_data_range.two_theta_min 5
_data_range.two_theta_max 100
_data_range.two_theta_step 0.05
loop_
_linked_structure.structure_id
_linked_structure.scale
{name} 10.0
"""
    )
    return root


def _axes(cell: tuple[float, ...]) -> np.ndarray:
    """The cell's vectors as columns, in Cartesian angstroms."""
    a, b, c = cell[:3]
    ca, cb, cg = np.cos(np.radians(cell[3:]))
    sg = np.sqrt(1 - cg**2)
    y = (ca - cb * cg) / sg
    return np.array([
        [a, b * cg, c * cb],
        [0, b * sg, c * y],
        [0, 0, c * np.sqrt(1 - cb**2 - y**2)],
    ])


def _orbit(position: np.ndarray, moment: np.ndarray, signed: list) -> list:
    """Each atom of a site's orbit once, with its moment in the lattice basis."""
    found: list = []
    for rotation, translation, sign in signed:
        at = (rotation @ position + translation) % 1
        if all(np.abs((at - old + 0.5) % 1 - 0.5).max() > 1e-6 for old, _ in found):
            found.append((at, sign * np.linalg.det(rotation) * rotation @ moment))
    return found


def _signed(child: edi.Structure) -> list:
    shifts = [
        (_operation(xyz)[1], int(xyz.split(',')[3]))
        for _, xyz in child.space_group_symop_magn_centering
    ]
    return [
        (_operation(xyz)[0], _operation(xyz)[1] + extra, int(xyz.split(',')[3]) * sign)
        for _, xyz in child.space_group_symop_magn_operation
        for extra, sign in shifts or [(np.zeros(3), 1)]
    ]


def _atoms(name: str) -> list:
    """The scattering length and the position of every atom of the parent's cell."""
    _, sites, filling, _ = PARENTS[name]
    still = [(*_operation(text), 1) for text in filling]
    return [
        (LENGTH[symbol] * occupancy, at)
        for symbol, position, _, occupancy in sites.values()
        for at, _ in _orbit(np.array([_number(v) for v in position]), np.zeros(3), still)
    ]


def _moments(child: edi.Structure, axes: np.ndarray) -> list:
    """The position and the Cartesian moment of every magnetic atom of the cell."""
    positions = {
        site.id: np.array([site.fract_x.value, site.fract_y.value, site.fract_z.value])
        for site in child.atom_sites
    }
    signed = _signed(child)
    out = []
    for row in child.atom_site_moment:
        along = [row.crystalaxis_x.value, row.crystalaxis_y.value, row.crystalaxis_z.value]
        start = np.array(along) / np.linalg.norm(axes, axis=0)
        out += [(at, axes @ moment) for at, moment in _orbit(positions[row.id], start, signed)]
    return out


def _form_factor(element: str, s2: float) -> float:
    *pairs, rest = J0[element]
    return rest + sum(a * np.exp(-b * s2) for a, b in zip(pairs[::2], pairs[1::2], strict=True))


def _reference(name: str, child: edi.Structure) -> dict[tuple[int, int, int], tuple[float, ...]]:
    """d, |F|^2 and |M_perp|^2 of every reflection down to D_MIN, by direct summation."""
    axes = _axes(PARENTS[name][0][2])
    reciprocal = np.linalg.inv(axes)
    atoms, moments = _atoms(name), _moments(child, axes)
    limits = [int(length / D_MIN) + 1 for length in np.linalg.norm(axes, axis=0)]
    out = {}
    for hkl in itertools.product(*(range(-limit, limit + 1) for limit in limits)):
        q = np.array(hkl) @ reciprocal
        length = np.linalg.norm(q)
        if length == 0 or 1 / length < D_MIN:
            continue
        waller = np.exp(-BISO * length**2 / 4)
        nuclear = waller * sum(b * np.exp(2j * np.pi * np.dot(hkl, at)) for b, at in atoms)
        strength = MAGNETIC_LENGTH * waller * _form_factor(PARENTS[name][3], length**2 / 4)
        total = strength * sum(m * np.exp(2j * np.pi * np.dot(hkl, at)) for at, m in moments)
        across = total - q * np.dot(q, total) / length**2
        out[hkl] = (1 / length, abs(nuclear) ** 2, float(np.vdot(across, across).real))
    return out


def _only(project: edi.Project, name: str) -> edi.BraggPdExperiment:
    experiment = project.experiments['scan']
    experiment = getattr(experiment, 'datasets', [experiment])[0]
    for link in experiment.linked_structures:
        link.enabled = link.structure_id == name
        link.scale.value = 10.0
    project.calculate()
    return experiment


@pytest.mark.parametrize('name', list(PARENTS))
def test_a_child_scatters_like_its_parent(tmp_path: Path, name: str) -> None:
    project = edi.Project.load(str(_write(tmp_path / name, name)))
    graph = edi.magnetic_candidate_graph(project, name, '0,0,0')
    maximal = [i for i, node in enumerate(graph.nodes) if node['level'] == 1 and node['bns']]
    assert maximal
    parent = np.array(_only(project, name).data.intensity_calc)
    added = edi.add_magnetic_candidates(project, name, graph, maximal, start_moments=True)['added']
    assert len(added) == len(maximal)
    wrong = []
    for child_name in added:
        child = project.structures[child_name]
        scan = _only(project, child_name)
        rows = scan.refln
        reference = _reference(name, child)
        strongest = [max(value[kind] for value in reference.values()) for kind in (1, 2)]
        assert strongest[1] > 0, child_name
        listed: dict = {}
        for h, k, ell, d, nuclear, magnetic in zip(
            rows.index_h,
            rows.index_k,
            rows.index_l,
            rows.d_spacing,
            rows.f_squared_calc,
            rows.f_m_perp_squared_calc,
            strict=True,
        ):
            if d < D_MIN * 1.001:
                continue
            expected = reference[int(h), int(k), int(ell)]
            listed.setdefault(round(d, 4), []).append((nuclear, magnetic))
            for value, kind in ((nuclear, 1), (magnetic, 2)):
                if abs(value - expected[kind]) > 2e-3 * strongest[kind - 1]:
                    wrong.append((
                        child_name,
                        (int(h), int(k), int(ell)),
                        kind,
                        float(value),
                        expected[kind],
                    ))
        for hkl, (d, *values) in reference.items():
            if d < D_MIN * 1.001:
                continue
            for kind in (0, 1):
                near = [row[kind] for row in listed.get(round(d, 4), [])]
                if values[kind] > 4e-3 * strongest[kind] and not any(
                    abs(value - values[kind]) < 2e-3 * strongest[kind] for value in near
                ):
                    wrong.append((child_name, hkl, 'missing', kind + 1, values[kind]))
        pattern = np.array(scan.data.component_intensities_nuclear)[:, 0]
        if np.abs(pattern - parent).max() > 1e-9 * parent.max():
            wrong.append((child_name, 'pattern', float(np.abs(pattern - parent).max())))
    assert not wrong, f'{len(wrong)} differences: {wrong[:12]}'


def _rows(project: edi.Project) -> dict[str, edi.Microstructure]:
    return {row.structure_id: row for row in project.experiments['scan'].microstructure}


def test_a_child_has_the_size_broadening_of_its_parent(tmp_path: Path) -> None:
    project = edi.Project.load(str(_write(tmp_path / 'nio', 'nio')))
    _rows(project)['nio'].size_lorentz.free = True
    graph = edi.magnetic_candidate_graph(project, 'nio', '0,0,0')
    maximal = [i for i, node in enumerate(graph.nodes) if node['level'] == 1 and node['bns']]
    added = edi.add_magnetic_candidates(project, 'nio', graph, maximal, start_moments=True)[
        'added'
    ]
    project.save_as(str(tmp_path / 'saved'))
    for held in (project, edi.Project.load(str(tmp_path / 'saved'))):
        rows = _rows(held)
        assert list(rows) == ['nio', *added]
        assert all(row.size_lorentz.value == 0.1 for row in rows.values())
        # As for texture, the children are free and the parent, which leaves the fit, is fixed.
        assert [row.size_lorentz.free for row in rows.values()] == [False] + [True] * len(added)


# Every row that names the structure: texture, aliases and constraints, beside its size and strain.
TEXTURE = """
loop_
_preferred_orientation.structure_id
_preferred_orientation.march_r
_preferred_orientation.march_random_fract
_preferred_orientation.index_h
_preferred_orientation.index_k
_preferred_orientation.index_l
nio 0.8 0.1() 0 0 1
"""
RELATIONS = """
loop_
_alias.id
_alias.parameter_unique_name
r scan.preferred_orientation.nio.march_r
f scan.preferred_orientation.nio.march_random_fract
gauss scan.microstructure.nio.size_gauss
lorentz scan.microstructure.nio.size_lorentz

loop_
_constraint.id
_constraint.expression
texture "r = 0.7 + f"
size "gauss = 0.5*lorentz"
"""


def test_a_textured_parent_gives_each_child_its_rows(tmp_path: Path) -> None:
    source = _write(tmp_path / 'nio', 'nio')
    for name, text in (('experiments/scan.edi', TEXTURE), ('analysis/analysis.edi', RELATIONS)):
        with (source / name).open('a') as file:
            file.write(text)
    project = edi.Project.load(str(source))
    graph = edi.magnetic_candidate_graph(project, 'nio', '0,0,0')
    maximal = [i for i, node in enumerate(graph.nodes) if node['level'] == 1 and node['bns']]
    added = edi.add_magnetic_candidates(project, 'nio', graph, maximal, start_moments=True)[
        'added'
    ]
    project.save_as(str(tmp_path / 'python'))
    subprocess.run(
        [sys.executable, '-m', 'edi', 'magnetic', 'add', str(source), '--parent', 'nio', '--k']
        + [
            '0,0,0',
            *(f'--node={node}' for node in maximal),
            '--output',
            str(tmp_path / 'command'),
        ],
        check=True,
        timeout=120,
    )
    for saved in ('python', 'command'):
        held = edi.Project.load(str(tmp_path / saved))
        scan = held.experiments['scan']
        names = ['nio', *added]
        assert [link.structure_id for link in scan.linked_structures] == names
        assert [row.structure_id for row in scan.preferred_orientation] == names
        assert list(_rows(held)) == names
        # The children's own constraints set their values.
        for child in added:
            scan.preferred_orientation[child].march_random_fract.value = 0.2
            _rows(held)[child].size_lorentz.value = 0.3
        held.calculate()
        for child in added:
            assert scan.preferred_orientation[child].march_r.value == pytest.approx(0.9)
            assert _rows(held)[child].size_gauss.value == pytest.approx(0.15)
        assert scan.preferred_orientation['nio'].march_r.value == pytest.approx(0.8)


def test_a_fit_keeps_the_ties_of_a_childs_cell(tmp_path: Path) -> None:
    # A hexagonal child's b follows its a, when a is set and when a fit moves it.
    project = edi.Project.load(str(_write(tmp_path / 'mnte', 'mnte')))
    graph = edi.magnetic_candidate_graph(project, 'mnte', '0,0,0')
    hexagonal = [
        i
        for i, node in enumerate(graph.nodes)
        if node['level'] == 1 and 143 <= int((node['bns'] or '0').split('.')[0]) <= 194
    ]
    added = edi.add_magnetic_candidates(project, 'mnte', graph, hexagonal, start_moments=True)
    (name, *_) = added['added']
    cell = project.structures[name].cell
    cell.length_a.value = 4.15
    _only(project, name)
    calculated = project.experiments['scan'].data
    rows = zip(calculated.two_theta, calculated.intensity_calc, strict=True)
    measured = ''.join(f'{x} {y} {max(y, 1) ** 0.5}\n' for x, y in rows)

    folder = tmp_path / 'measured'
    project.save_as(str(folder))
    scan = folder / 'experiments/scan.edi'
    scan.write_text(
        re.sub(r'(?m)^_data_range.*\n', '', scan.read_text())
        + '\nloop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n'
        + measured
    )
    project = edi.Project.load(str(folder))
    cell = project.structures[name].cell
    cell.length_a.value = 4.148
    cell.length_a.free = True
    project.analysis.fit()
    assert cell.length_a.value == pytest.approx(4.15, abs=1e-3)
    assert cell.length_b.value == cell.length_a.value


def test_a_group_in_an_equivalent_setting_keeps_the_table(tmp_path: Path) -> None:
    # The analysis writes 137.513 in -a,-b,c. Its operators are the table's, so positions fit.
    group = 'P 42/n m c'
    cell = (7.33, 7.33, 7.66, 90, 90, 90)
    sites = {
        'Mn': ('Mn', (0, 0, 0), 'e', 1),
        'O1': ('O', (0.25, 0.07, 0.96), 'g', 1),
        'O3': ('O', (0.44, -0.44, 0.25), 'f', 1),
    }
    PARENTS['p42nmc'] = ((group, '2', cell), sites, [], 'Mn')
    try:
        project = edi.Project.load(str(_write(tmp_path / 'p42nmc', 'p42nmc')))
    finally:
        del PARENTS['p42nmc']
    graph = edi.magnetic_candidate_graph(project, 'p42nmc', '0,0,0')
    node = [i for i, node in enumerate(graph.nodes) if node['bns'] == '137.513']
    (name,) = edi.add_magnetic_candidates(project, 'p42nmc', graph, node)['added']
    project.save_as(str(tmp_path / 'saved'))
    for held in (project, edi.Project.load(str(tmp_path / 'saved'))):
        child = held.structures[name]
        assert (child.space_group.name_h_m, child.space_group.coord_system_code) == (group, '2')
        sites = child.atom_sites
        sites['O1'].fract_y.free = sites['O3'].fract_x.free = True
        assert 'fract_y' in [parameter.name for parameter in held.free_parameters]
