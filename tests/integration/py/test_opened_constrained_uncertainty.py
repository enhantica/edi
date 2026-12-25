# SPDX-License-Identifier: BSD-3-Clause
"""A project opens with the uncertainty its file states for a constrained value.

The background is a + b u + c u^2 with u = (x - 40) / 40 and c = a - b. One fit varies a and b, so
the uncertainty of c holds both of theirs and their correlation; the model is linear, and least
squares gives it in closed form. Fixing a or b after that fit changes no fitted value, and the
file has no other place for the share of the fixed one.
"""

import re
import shutil

import edi
import pytest
from edi.__main__ import main

from tests.integration.py.test_undo_constrained_uncertainty import (
    closed_form,
    project_in,
    terms,
    two_digits,
    written,
)

FIRST = two_digits(closed_form('two', 'ab', {}))


def files(folder):
    """Return the bytes of every file, without the line that holds the time of the save."""
    return {
        path.relative_to(folder).as_posix(): re.sub(
            rb'(?m)^_metadata\.last_modified .*$', b'', path.read_bytes()
        )
        for path in sorted(folder.rglob('*'))
        if path.is_file()
    }


def fitted_project(folder):
    project = project_in(folder, 'two')
    project.analysis.fit()
    return project


def save(project, folder):
    """Save and answer the folder; its file must state the closed form of the first fit."""
    project.save_as(folder)
    assert written(folder) == FIRST, 'the file states the uncertainty of c from the fit of a and b'
    return folder


@pytest.fixture(scope='module', params=['a', 'b', None], ids=['a-fixed', 'b-fixed', 'none-fixed'])
def fitted(request, tmp_path_factory):
    """Fit a and b, fix one of them or none, and save."""
    folder = tmp_path_factory.mktemp('fitted')
    project = fitted_project(folder / 'input')
    if request.param:
        terms(project)[request.param].free = False
    return save(project, folder / 'saved')


@pytest.fixture
def saved(fitted, tmp_path):
    return shutil.copytree(fitted, tmp_path / 'saved')


@pytest.fixture(scope='module')
def fitted_a_fixed(tmp_path_factory):
    folder = tmp_path_factory.mktemp('a-fixed')
    project = fitted_project(folder / 'input')
    terms(project)['a'].free = False
    return save(project, folder / 'saved')


@pytest.fixture
def a_fixed(fitted_a_fixed, tmp_path):
    return shutil.copytree(fitted_a_fixed, tmp_path / 'saved')


def share_of_b(folder):
    """Return the uncertainty the file states for b, which is all c has from b alone."""
    return two_digits(terms(edi.Project.load(folder))['b'].uncertainty)


def shown(project):
    """Return the uncertainty of c in the two digits a file holds."""
    return two_digits(terms(project)['c'].uncertainty)


def test_an_opened_project_shows_the_uncertainty_of_its_file(saved):
    assert shown(edi.Project.load(saved)) == FIRST, (
        'c has the uncertainty the file states, whatever was fixed after the fit'
    )


def test_a_project_saved_unchanged_keeps_every_byte(saved):
    before = files(saved)
    opened = edi.Project.load(saved)
    opened.save()
    after = files(saved)
    assert after.keys() == before.keys(), 'a save without a change adds and removes no file'
    assert [name for name in before if after[name] != before[name]] == [], (
        'a save without a change writes every file as it was'
    )
    assert shown(opened) == FIRST, 'the save leaves the uncertainty in the open project'
    assert shown(edi.Project.load(saved)) == FIRST, 'a second opening shows it as well'


def test_the_command_line_keeps_the_uncertainty_of_the_file(a_fixed):
    assert main(['bonds', 'margin', str(a_fixed), 'phase', '0.3']) == 0, 'a bond rule is saved'
    assert written(a_fixed) == FIRST, 'a command that saves the project keeps the uncertainty'


def test_a_second_fit_replaces_the_kept_uncertainty_and_undo_returns_it(a_fixed):
    project = edi.Project.load(a_fixed)
    second = closed_form('two', 'b', {'a': terms(project)['a'].value})
    project.analysis.fit()
    assert terms(project)['c'].uncertainty == pytest.approx(second, rel=1e-5), (
        'with a held, the second fit gives c the uncertainty of b alone'
    )
    project._undo_fit()
    assert shown(project) == FIRST, 'Undo gives the uncertainty of the opened file back'


def test_without_a_free_source_a_symmetry_follower_has_none_either(a_fixed):
    """The fit also names the edge of a cube, and all it names is fixed in the file."""
    add_phase(a_fixed)
    replace_in(a_fixed / 'experiments/bank.edi', [('2.00(52)', '2.00')])
    replace_in(
        a_fixed / 'structures/extra.edi',
        [(f'_cell.length_{axis} 4.6(1)', f'_cell.length_{axis} 4.60') for axis in 'abc'],
    )
    row = 'bank.background.2.coef 2.00 0.52\n'
    replace_in(a_fixed / 'analysis/analysis.edi', [(row, row + 'extra.cell.length_a 4.60 0.10\n')])
    project = edi.Project.load(a_fixed)
    cell = project.structures['extra'].cell
    assert terms(project)['c'].uncertainty is None, 'c has no source with an uncertainty'
    edges = [getattr(cell, f'length_{axis}').uncertainty for axis in 'abc']
    assert edges == [None] * 3, 'nor has an edge that follows a fixed one'
    project.save()
    again = edi.Project.load(a_fixed)
    assert terms(again)['c'].uncertainty is None, 'the same after a save'


def test_without_a_free_source_the_constrained_value_has_none(tmp_path):
    project = fitted_project(tmp_path / 'input')
    for name in 'ab':
        terms(project)[name].free = False
    project.save_as(tmp_path / 'saved')
    assert terms(edi.Project.load(tmp_path / 'saved'))['c'].uncertainty is None, (
        'no source has an uncertainty in the file, so c has none'
    )


def test_a_fixed_source_typed_anew_leaves_only_the_other_one(a_fixed, tmp_path):
    project = edi.Project.load(a_fixed)
    other = two_digits(terms(project)['b'].uncertainty)
    assert other != FIRST, 'b alone gives c another uncertainty than the fit'
    terms(project)['a'].value = 6.0
    assert shown(project) == other, 'c has the uncertainty of b alone at once'
    project.analysis.calculate()
    assert shown(project) == other, 'c is worked out anew with the pattern, before any save'
    project.save_as(tmp_path / 'typed')
    for each in (project, edi.Project.load(tmp_path / 'typed')):
        c = terms(each)['c']
        assert c.value == pytest.approx(6.0 - terms(each)['b'].value), 'c follows the typed value'
        assert two_digits(c.uncertainty) == other, (
            'c = a - b with a typed has the uncertainty of b alone'
        )


def free_again(project):
    terms(project)['a'].free = True


def type_the_fitted_number_into_a_free_source(project):
    a = terms(project)['a']
    fitted = a.value
    a.free = True
    a.value = fitted + 1
    a.value = fitted


@pytest.mark.parametrize('change', [free_again, type_the_fitted_number_into_a_free_source])
def test_a_free_source_without_an_uncertainty_does_not_count(a_fixed, tmp_path, change):
    project = edi.Project.load(a_fixed)
    other = two_digits(terms(project)['b'].uncertainty)
    change(project)
    assert shown(project) == other, 'c has the uncertainty of b alone at once'
    project.save_as(tmp_path / 'changed')
    assert shown(project) == other, 'the save does not change it'
    assert written(tmp_path / 'changed') == other, 'the file states the same'
    assert shown(edi.Project.load(tmp_path / 'changed')) == other, 'a new opening shows the same'


def test_a_fixed_source_typed_and_typed_back_counts_again(a_fixed):
    project = edi.Project.load(a_fixed)
    a = terms(project)['a']
    fitted = a.value
    a.value = fitted + 1
    assert shown(project) != FIRST, 'with another value a no longer counts'
    a.value = fitted
    assert shown(project) == FIRST, 'fixed at its fitted value a counts again at once'
    project.save()
    assert shown(project) == FIRST, 'the save does not change it'
    assert written(a_fixed) == FIRST, 'the file states the same'
    assert shown(edi.Project.load(a_fixed)) == FIRST, 'a new opening shows the same'


def replace_in(path, pairs):
    text = path.read_text('utf-8')
    for old, new in pairs:
        assert text.count(old) == 1, f'the file has {old!r} once'
        text = text.replace(old, new)
    path.write_text(text, 'utf-8')


def test_a_file_with_the_share_of_the_other_source_opens_with_the_fitted_number(a_fixed):
    """Up to 26.20 the save after an opening wrote the share of b alone."""
    wrong, right = round(100 * share_of_b(a_fixed)), round(100 * FIRST)
    assert wrong != right, 'the two numbers differ'
    replace_in(a_fixed / 'experiments/bank.edi', [(f'3.00({right})', f'3.00({wrong})')])
    project = edi.Project.load(a_fixed)
    assert shown(project) == FIRST, 'the list of the fit gives the number back'
    project.save()
    assert written(a_fixed) == FIRST, 'the next save repairs the file'


def state(project, name='c'):
    return terms(project)[name].uncertainty_state


def test_an_undetermined_source_leaves_the_constrained_value_undetermined(a_fixed):
    share = f'{share_of_b(a_fixed):.2f}'
    replace_in(
        a_fixed / 'experiments/bank.edi',
        [(f'3.00({round(100 * FIRST)})', '3.00()'), (f'2.00({share[2:]})', '2.00()')],
    )
    replace_in(
        a_fixed / 'analysis/analysis.edi',
        [
            (f'bank.background.2.coef 2.00 {share}\n', 'bank.background.2.coef 2.00 ?\n'),
            ('bank.background.2.coef -0.93', 'bank.background.2.coef 0'),
        ],
    )
    unknown = ('unknown', None)
    project = edi.Project.load(a_fixed)
    assert state(project, 'b') == unknown, 'the fit left b undetermined'
    assert state(project) == unknown, 'c is undetermined after the opening'
    terms(project)['a'].free = False
    assert state(project) == unknown, 'fixing a once more changes nothing'
    project.structure.cell.length_a.value = 4.2
    project.analysis.calculate()
    assert state(project) == unknown, 'c is undetermined after an edit of another value'
    project.save()
    assert state(project) == unknown, 'c is undetermined after the save'
    text = (a_fixed / 'experiments/bank.edi').read_text('utf-8')
    assert re.search(r'(?m)^3 2 [0-9.]+\(\)$', text), 'the file has the empty brackets for c'
    assert state(edi.Project.load(a_fixed)) == unknown, 'a new opening shows the same'


def test_a_value_constrained_to_a_constrained_one_keeps_its_uncertainty(tmp_path):
    project_in(tmp_path / 'input', 'two')
    analysis = tmp_path / 'input/analysis/analysis.edi'
    text = analysis.read_text('utf-8')
    alias, relation = 'c bank.background.3.coef\n', '"c = a - b"\n'
    assert text.count(alias) == text.count(relation) == 1, (
        'the project has the names and c = a - b'
    )
    analysis.write_text(
        text.replace(alias, alias + 'd bank.instrument_profile.broad_lorentz_x\n').replace(
            relation, relation + '"d = 2*c"\n'
        ),
        'utf-8',
    )
    project = edi.Project.load(tmp_path / 'input')
    project.analysis.fit()
    terms(project)['a'].free = False
    project.save_as(tmp_path / 'saved')
    opened = edi.Project.load(tmp_path / 'saved')
    double = opened.experiments['bank'].instrument_profile.broad_lorentz_x.uncertainty
    assert shown(opened) == FIRST, 'c keeps the uncertainty of the fit'
    assert two_digits(double) == two_digits(2 * closed_form('two', 'ab', {})), (
        'd = 2 c keeps twice the uncertainty of c'
    )


def add_phase(folder, *, method='', enabled='true', intensities=''):
    """Add a second phase whose cell has an uncertainty, as a fit leaves it."""
    lines = ['data_extra', '', '_edi.schema_version 4', '', method, '']
    lines += [f'_cell.length_{axis} 4.6(1)' for axis in 'abc']
    lines += [f'_cell.angle_{name} 90' for name in ('alpha', 'beta', 'gamma')]
    lines += ['', '_space_group.name_h_m "P m -3 m"', '']
    if not method:
        names = (
            'id',
            'type_symbol',
            'fract_x',
            'fract_y',
            'fract_z',
            'occupancy',
            'adp_iso',
            'adp_type',
        )
        lines += ['loop_', *(f'_atom_site.{name}' for name in names), 'Si Si 0 0 0 1 0.5 Biso', '']
    (folder / 'structures/extra.edi').write_text('\n'.join(lines), 'utf-8')
    bank = folder / 'experiments/bank.edi'
    text = bank.read_text('utf-8')
    head = '_linked_structure.weight_fraction\nphase 0 1.0\n'
    assert text.count(head) == 1, 'the experiment has one phase'
    text = text.replace(
        head, f'_linked_structure.enabled\nphase 0 true\nextra 0.001 {enabled}\n' + intensities
    )
    bank.write_text(text, 'utf-8')


def test_a_project_with_a_phase_switched_off_opens(a_fixed):
    add_phase(a_fixed, enabled='false')
    project = edi.Project.load(a_fixed)
    assert project.structures['extra'].cell.length_a.uncertainty == pytest.approx(0.1), (
        'the phase left out keeps the uncertainty of its cell'
    )
    assert shown(project) == FIRST, 'c keeps its uncertainty beside a phase that is switched off'


def test_a_project_with_extracted_intensities_opens(a_fixed):
    rows = ''.join(f'extra {index} 100(7)\n' for index in ('1 0 0', '1 1 0', '1 1 1', '2 0 0'))
    names = ('structure_id', 'index_h', 'index_k', 'index_l', 'f_squared')
    loop = '\nloop_\n' + ''.join(f'_extracted_intensity.{name}\n' for name in names)
    add_phase(a_fixed, method='_structure.calc_method pawley', intensities=loop + rows)
    project = edi.Project.load(a_fixed)
    assert shown(project) == FIRST, 'c keeps its uncertainty beside extracted intensities'
