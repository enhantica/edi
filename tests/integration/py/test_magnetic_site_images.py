"""A site of a magnetic structure counts the atoms that its written operations make."""

from __future__ import annotations

import shutil
from pathlib import Path

import edi
import numpy as np
import pytest

from tests import test_magnetic_child_reflections as children

ROOT = Path(__file__).resolve().parents[3]
LENGTH_FM = 10.0  # 1 in the units of |F|^2, 10^-12 cm
REFLECTIONS = 300

# Two more hexagonal parents with an atom at 1/3, 2/3, z: their children are C m m m and C 1 2/m 1.
THIRDS = {
    'p6mmm': (
        ('P 6/m m m', 'h', (5.0, 5.0, 4.1, 90, 90, 120)),
        {'Mn': ('Mn', (0.5, 0, 0), 'f', 1), 'Te': ('Te', ('1/3', '2/3', 0), 'c', 1)},
        (),
        'Mn',
    ),
    'p3m1': (
        ('P -3 m 1', 'h', (4.0, 4.0, 6.5, 90, 90, 120)),
        {'Mn': ('Mn', (0, 0, 0), 'a', 1), 'Te': ('Te', ('1/3', '2/3', 0.24), 'd', 1)},
        (),
        'Mn',
    ),
}


def _is_magnetic(path: Path) -> bool:
    text = path.read_text(encoding='utf-8')
    return '_space_group_magn' in text or '_atom_site_moment' in text


BUNDLED = {
    f'{path.parents[2].name}-{path.stem}': path
    for path in sorted((ROOT / 'tests/fixtures/projects').glob('*/project/structures/*.edi'))
    if _is_magnetic(path)
}


# The slowest cases run at night, in tests/system/py/test_large_magnetic_site_images.py.
LARGE = {
    name
    for name in BUNDLED
    if name.startswith(('pd-neut-cwl_ceb6-d20-', 'pd-neut-tof_ho2bacuo5-wish-'))
}


def _operations(structure: edi.Structure) -> list[tuple[np.ndarray, np.ndarray]]:
    """The rotations and translations the structure itself writes."""
    written = [children._operation(xyz) for _, xyz in structure.space_group_symop_magn_operation]
    shifts = [
        children._operation(xyz)[1] for _, xyz in structure.space_group_symop_magn_centering
    ] or [np.zeros(3)]
    assert written, 'a magnetic structure writes its operations'
    return [(rotation, start + shift) for shift in shifts for rotation, start in written]


def _orbit(operations: list[tuple[np.ndarray, np.ndarray]], point: list[float]) -> np.ndarray:
    images: list[np.ndarray] = []
    for rotation, translation in operations:
        image = rotation @ point + translation
        if all(np.abs((image - old + 0.5) % 1 - 0.5).max() > 1e-4 for old in images):
            images.append(image)
    return np.array(images)


def _point(site: edi.AtomSite) -> list[float]:
    return [site.fract_x.value, site.fract_y.value, site.fract_z.value]


def _project(root: Path, source: Path) -> edi.Project:
    """One bundled structure behind a short constant-wavelength pattern."""
    children._write(root, 'nio')
    (root / 'structures/nio.edi').unlink()
    shutil.copy(source, root / 'structures')
    scan = root / 'experiments/scan.edi'
    scan.write_text(scan.read_text().replace('nio 10.0', f'{source.stem} 10.0'))
    return _coarse(root)


def _coarse(root: Path) -> edi.Project:
    """The reflections matter here, not the pattern."""
    scan = root / 'experiments/scan.edi'
    text = scan.read_text()
    assert 'two_theta_max 100' in text and 'two_theta_step 0.05' in text
    text = text.replace('two_theta_max 100', 'two_theta_max 40')
    scan.write_text(text.replace('two_theta_step 0.05', 'two_theta_step 1'))
    return edi.Project.load(str(root))


def _orbits(structure: edi.Structure) -> dict[str, np.ndarray]:
    operations = _operations(structure)
    return {site.id: _orbit(operations, _point(site)) for site in structure.atom_sites}


def _check(project: edi.Project, names: list[str], folder: Path) -> None:
    orbits = {name: _orbits(project.structures[name]) for name in names}
    project.save_as(str(folder))
    opened = edi.Project.load(str(folder))
    for name in names:
        for site in opened.structures[name].atom_sites:
            off = np.abs((orbits[name][site.id] - _point(site) + 0.5) % 1 - 0.5).max(axis=1).min()
            assert off < 2e-6, f'{name} {site.id}: the saved point is an image of the written one'
        _check_count(project, name, orbits[name])


def _check_count(project: edi.Project, name: str, orbits: dict[str, np.ndarray]) -> None:
    structure = project.structures[name]
    structure.scattering_lengths_fm = {
        site.type_symbol: LENGTH_FM for site in structure.atom_sites
    }
    # A different weight for each site, so that no miscounted site can hide behind another.
    weights = {}
    for number, site in enumerate(structure.atom_sites, start=1):
        weights[site.id] = 1 / (number + 1) ** 0.5
        site.occupancy.value = weights[site.id]
        site.adp_type = 'Biso'
        site.adp_iso.value = 0.0
    rows = children._only(project, name).refln
    hkl = np.array([rows.index_h, rows.index_k, rows.index_l], dtype=float).T[:REFLECTIONS]
    found = np.array(rows.f_squared_calc)[:REFLECTIONS]
    amplitude = sum(
        weights[site] * np.exp(2j * np.pi * hkl @ images.T).sum(axis=1)
        for site, images in orbits.items()
    )
    counts = {site: len(images) for site, images in orbits.items()}
    assert np.abs(found - np.abs(amplitude) ** 2).max() < 1e-3 * found.max(), (
        f'{name}: |F|^2 is that of the images the written operations make, {counts}'
    )


def check_bundled(tmp_path: Path, case: str) -> None:
    project = _project(tmp_path / 'project', BUNDLED[case])
    (structure,) = project.structures
    _check(project, [structure.name], tmp_path / 'saved')


def check_children(tmp_path: Path, parent: str) -> None:
    project = _coarse(children._write(tmp_path / 'project', parent))
    graph = edi.magnetic_candidate_graph(project, parent, '0,0,0')
    maximal = [i for i, node in enumerate(graph.nodes) if node['level'] == 1 and node['bns']]
    added = edi.add_magnetic_candidates(project, parent, graph, maximal, start_moments=True)
    _check(project, added['added'], tmp_path / 'saved')


@pytest.mark.parametrize('case', sorted(set(BUNDLED) - LARGE))
def test_a_bundled_magnetic_site_counts_its_written_images(tmp_path: Path, case: str) -> None:
    check_bundled(tmp_path, case)


@pytest.mark.parametrize('parent', ['mnte', *THIRDS, 'lbco'])
def test_a_child_written_in_its_parents_axes_counts_its_images(
    tmp_path: Path, monkeypatch: pytest.MonkeyPatch, parent: str
) -> None:
    if parent in THIRDS:
        monkeypatch.setitem(children.PARENTS, parent, THIRDS[parent])
    check_children(tmp_path, parent)
