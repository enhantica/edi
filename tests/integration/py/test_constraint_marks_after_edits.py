"""Which parameters a relation sets, read again after every kind of edit."""

import time
import warnings

import edi as engine

from tests.fixtures.constraint_expressions.project import materialize

ALIASES = [('a', 'phase.atom_site.A.adp_iso'), ('b', 'phase.atom_site.B.adp_iso')]
CUBIC = 'P m -3 m'
# An earlier fit that took the displacement of A from 0.21 to the 0.3 of the file.
FIT = """
_fit_result.result_kind deterministic
_fit_result.success true
_fit_result.iterations 7
_fit_result.scope single
loop_
_fit_result_parameter.id
_fit_result_parameter.value
_fit_result_parameter.uncertainty
phase.atom_site.A.adp_iso 0.3 0.01
loop_
_fit_parameter.id
_fit_parameter.start_value
_fit_parameter.start_uncertainty
structure.A.adp_iso 0.21 0.02
"""


def model(folder):
    made = materialize(folder, ALIASES, ['b = 2*a + 1'], symmetry=True)
    with (made / 'analysis/analysis.edi').open('a', encoding='utf-8') as analysis:
        analysis.write(FIT)
    return engine.Project.load(made)


def marks(project):
    # Each parameter is asked by itself, as a table or a script asks.
    return [
        (parameter.name, parameter.user_constrained, parameter.symmetry_constrained)
        for parameter in project.parameters
    ]


def fresh_marks(project, folder):
    project.save_as(folder)
    return marks(engine.Project.load(folder))


def test_marks_after_each_edit_are_those_of_a_freshly_loaded_project(tmp_path):
    project, other = model(tmp_path / 'one'), model(tmp_path / 'two')
    relation = project.analysis.constraints['b']
    sites = project.structure.atom_sites
    cell, group = project.structure.cell, project.structure.space_group

    def undo():
        project._undo_fit()
        assert sites[0].adp_iso.value == 0.21, 'Undo gives A the value it had before the fit'

    steps = [
        # name, edit, is B's displacement set by the constraint, is b set by the symmetry
        ('loaded', lambda: None, True, True),
        ('fit undone', undo, True, True),
        ('constraint off', lambda: setattr(relation, 'enabled', False), False, True),
        ('constraint on', lambda: setattr(relation, 'enabled', True), True, True),
        ('triclinic', lambda: setattr(group, 'name_h_m', 'P 1'), True, False),
        ('cubic again', lambda: setattr(group, 'name_h_m', CUBIC), True, True),
        ('atom removed', lambda: sites.remove('B'), None, True),
    ]
    untouched = marks(other)
    for index, (name, edit, constrained, symmetric) in enumerate(steps):
        with warnings.catch_warnings():
            warnings.simplefilter('ignore')  # an edit says which names and flags went with it
            edit()
        seen = marks(project)
        assert marks(other) == untouched, f'{name}: the edit of one project leaves the other alone'
        assert marks(project) == seen, f'{name}: reading the other project changes no answer'
        assert seen == fresh_marks(project, tmp_path / f'saved-{index}'), (
            f'{name}: the marks are those of the same project loaded anew'
        )
        assert cell.length_b.symmetry_constrained is symmetric, (
            f'{name}: the cubic cell sets b, the triclinic one does not'
        )
        if constrained is None:
            assert len(sites) == 1 and not any(user for _, user, _ in seen), (
                f'{name}: the constraint goes with the atom it was for'
            )
        else:
            assert sites[1].adp_iso.user_constrained is constrained, (
                f'{name}: the displacement of B follows its constraint while that is on'
            )


def test_a_loop_over_all_parameters_reads_the_relations_once(tmp_path):
    project = model(tmp_path / 'project')
    parameters = list(project.parameters)
    length = project.structure.cell.length_a

    def seconds(*, edited):
        start = time.process_time()
        for index, parameter in enumerate(parameters):
            if edited:
                length.value = 4.1 + 1e-6 * (index % 2)
            assert parameter.user_constrained in {True, False}, 'Each parameter gives its mark'
        return time.process_time() - start

    # An edit before every read makes each one read the relations again. Both loops run on the
    # same machine in turn, and the quickest of each counts.
    both = [(seconds(edited=False), seconds(edited=True)) for _ in range(7)]
    plain, edited = (min(times) for times in zip(*both, strict=True))
    assert plain < edited / 2, (
        f'A loop without an edit reads the relations once: {plain:.4f} s against {edited:.4f} s'
    )
