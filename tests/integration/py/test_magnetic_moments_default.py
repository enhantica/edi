"""Owner decision, 2026-12-10 17:15 CET, amending ADR-0078 and ADR-0122."""

import edi
import numpy as np

from tests.fixtures.constraint_expressions.project import materialize
from tests.fixtures.magnetic_type_iv.generate_gui import parent

GAMMA = '0,0,0'


def _measured_parent(tmp_path):
    project = materialize(
        tmp_path / 'project', observations=[(20 + i / 10, 100) for i in range(801)]
    )
    (project / 'structures/phase.edi').write_text(parent(name='phase'))
    return project


def _add(project, **options):
    graph = edi.magnetic_candidate_graph(project, 'phase', GAMMA)
    rows = [i for i, row in enumerate(graph.nodes) if row['bns'] and row['moment_allowed']]
    assert len(rows) > 1, 'The Pnma parent must offer a choice of magnetic groups at Gamma'
    result = edi.add_magnetic_candidates(project, 'phase', graph, rows[:1], **options)
    assert len(result['added']) == 1, 'Add must create one structure for the one selected group'
    return project.structures[result['added'][0]]


def _moments(structure):
    return {
        site.id: (site.crystalaxis_x.value, site.crystalaxis_y.value, site.crystalaxis_z.value)
        for site in structure.atom_site_moment
    }


def _pattern(project):
    project.analysis.calculate()
    return np.asarray(project.experiments['bank'].data.intensity_calc).copy()


def _same_moments(actual, expected):
    assert set(actual) == set(expected), 'Both representations must keep the same magnetic sites'
    for site, components in expected.items():
        np.testing.assert_allclose(
            actual[site],
            components,
            atol=1e-10,
            rtol=1e-10,
            err_msg=f'Magnetic moment at {site} must survive representation changes',
        )


def test_python_add_defaults_to_moments(tmp_path):
    project = edi.Project.load(str(_measured_parent(tmp_path)))
    child = _add(project)
    assert list(child.mode_families) == [], 'Default Add must leave all mode families disabled'
    assert any(np.linalg.norm(moment) > 1 for moment in _moments(child).values()), (
        'Default Add must create actual nonzero atom-site moments'
    )


def test_equal_moments_give_equal_patterns_and_survive_enabling_modes(tmp_path):
    source = _measured_parent(tmp_path)
    by_site = edi.Project.load(str(source))
    by_mode = edi.Project.load(str(source))
    parent_pattern = _pattern(by_site)
    site_child = _add(by_site, parameters='moments')
    mode_child = _add(by_mode, parameters='modes')
    assert list(site_child.mode_families) == [], 'Explicit Moments must leave every family off'
    assert list(mode_child.mode_families) == ['mag'], 'Explicit Symmetry modes must enable mag'
    original = _moments(site_child)
    _same_moments(_moments(mode_child), original)
    site_pattern = _pattern(by_site)
    assert np.max(np.abs(site_pattern - parent_pattern)) > 1, (
        'The measured bank must respond to the added magnetic child'
    )
    np.testing.assert_allclose(
        _pattern(by_mode),
        site_pattern,
        atol=1e-8,
        rtol=1e-10,
        err_msg='Equal site moments must give the same calculated bank in both representations',
    )
    site_child.mode_families = ['mag']
    assert list(site_child.mode_families) == ['mag'], (
        'Enabling magnetic modes must convert the child'
    )
    _same_moments(_moments(site_child), original)
    np.testing.assert_allclose(
        _pattern(by_site),
        site_pattern,
        atol=1e-8,
        rtol=1e-10,
        err_msg='Enabling magnetic modes later must retain the entire calculated bank',
    )
