"""What leaves a project takes its aliases and constraints along (ADR-0024, point 11).

The names, values and states expected are those each test writes into its project's files.
"""

import json
import os
import re
import shutil
import subprocess
import sys
import warnings
from dataclasses import dataclass
from pathlib import Path

import edi
import pytest

from tests.fixtures.removed_names import projects


def rows(project):
    analysis = project.analysis
    return (
        {row.id: row.parameter_unique_name for row in analysis.aliases},
        {row.id: row.expression for row in analysis.constraints},
    )


def told(action):
    """The warnings of the action, as one text."""
    with warnings.catch_warnings(record=True) as caught:
        warnings.simplefilter('always')
        action()
    return '\n'.join(str(one.message) for one in caught if one.category is UserWarning)


def named(text, aliases, constraints):
    """The ids of the rows the text names: a constraint by its id or its expression."""
    found = set()
    for name, expression in constraints.items():
        if expression in text:
            found.add(name)
            text = text.replace(expression, '')
    return found | {
        name
        for name in (*aliases, *constraints)
        if re.search(rf'(?<![\w.]){re.escape(name)}(?![\w.])', text)
    }


def state(parameter):
    return parameter.value, parameter.uncertainty, parameter.free


def states(owner):
    return [(one.name, *state(one)) for one in owner.parameters]


def reopened(project, folder):
    project.save_as(str(folder))
    return edi.Project.load(folder)


def command(*arguments):
    return subprocess.run(
        [sys.executable, '-m', 'edi', *map(str, arguments)],
        capture_output=True,
        text=True,
        check=False,
        timeout=60,
    )


def test_d1a_goes_with_its_names_and_the_rest_calculates_fits_and_saves(tmp_path):
    project = edi.Project.load(projects.pbso4(tmp_path / 'pbso4'))
    lab = project.experiments['lab']
    project.calculate()
    before = states(lab), states(project.structures['pbso4'])
    tied = project.analysis.aliases['x_s_l'].param
    assert state(tied) == (0.02, 0.03, False), 'the tied asymmetry starts as the file gives it'

    text = told(lambda: project.experiments.remove('d1a'))

    gone = {'n_s_l', 'n_d_l', 'constraint_1', 'constraint_3'}
    every = projects.PBSO4_ALIASES, projects.PBSO4_CONSTRAINTS
    assert named(text, *every) == gone, (
        'the warning names what went along and nothing else: ' + text
    )
    left = (
        {name: projects.PBSO4_ALIASES[name] for name in ('x_s_l', 'x_d_l')},
        {'constraint_2': projects.PBSO4_CONSTRAINTS['constraint_2']},
    )
    assert rows(project) == left, 'the names of the laboratory pattern stay as they are'
    assert not tied.user_constrained, 'nothing sets the asymmetry any more'
    assert (states(lab), states(project.structures['pbso4'])) == before, (
        'a parameter that stays keeps its value, its uncertainty and its Free box'
    )

    project.calculate()
    folder = tmp_path / 'saved'
    saved = reopened(project, folder)
    assert rows(saved) == left, 'the saved project holds the names that stay'
    assert state(saved.analysis.aliases['x_s_l'].param)[::2] == (0.02, False), (
        'the asymmetry that lost its constraint is not free after opening either'
    )
    project.analysis.fit()
    assert rows(reopened(project, tmp_path / 'fitted')) == left, 'the fitted project opens again'

    fit = command('fit', folder)
    assert fit.returncode == 0, (
        'the command line fits the saved project: ' + fit.stdout + fit.stderr
    )


def test_an_experiment_file_deleted_by_hand_names_what_to_delete(tmp_path):
    folder = projects.without_d1a_file(tmp_path / 'without-d1a-file')
    analysis = folder / 'analysis/analysis.edi'
    text = analysis.read_text(encoding='utf-8')
    gone = {'n_s_l', 'n_d_l', 'constraint_1', 'constraint_3'}
    every = projects.PBSO4_ALIASES, projects.PBSO4_CONSTRAINTS

    with pytest.raises(Exception, match=r'analysis/analysis\.edi') as refusal:
        edi.Project.load(folder)
    assert named(str(refusal.value), *every) == gone, 'the refusal names each row to delete'

    fit = command('fit', folder)
    said = fit.stdout + fit.stderr
    assert fit.returncode != 0, 'the command line refuses the project too'
    assert 'analysis/analysis.edi' in said, 'the command line names the file: ' + said
    assert named(said, *every) == gone, 'the command line names each row to delete: ' + said
    assert analysis.read_text(encoding='utf-8') == text, 'a refused project is not written'

    # Doing what the message says opens and fits the project.
    repaired = projects.without_d1a_names(tmp_path / 'without-d1a-names')
    fit = command('fit', repaired)
    assert fit.returncode == 0, 'the repaired project fits: ' + fit.stdout + fit.stderr


@dataclass
class Removal:
    gone: str  # the parameter that goes
    follower: str  # the parameter that `follower = 2*gone` set, which stays
    value: float  # twice the value of the one that goes
    act: object
    prepare: object = None


def unlink_everywhere(project, name):
    for experiment in project.experiments:
        experiment.linked_structures.remove(name)


def polynomial_bank(project):
    """The bank read again from a file whose background is of another type."""
    source = Path(str(project.location))
    other = source.parent / 'polynomial'
    shutil.copytree(source, other)
    bank = other / 'experiments/bank.edi'
    text = bank.read_text(encoding='utf-8')
    start, end = text.index('_background.type'), text.index('loop_\n_data.two_theta')
    bank.write_text(
        text[:start]
        + '_background.type polynomial\n_background.origin 40\nloop_\n_background.id\n'
        + '_background.order\n_background.coef\nbase 0 4\n\n'
        + text[end:],
        encoding='utf-8',
    )
    (other / 'analysis/analysis.edi').write_text(
        '_edi.schema_version 3\n_fitting_mode.type joint\n', encoding='utf-8'
    )
    project.experiments.add(edi.Project.load(other).experiments['bank'])


REMOVALS = {
    'experiment': Removal(
        'bank.linked_structure.other.scale',
        'twin.linked_structure.phase.scale',
        0.8,
        lambda project: project.experiments.remove('bank'),
    ),
    'experiment replaced': Removal(
        'bank.background.left.intensity',
        'twin.linked_structure.phase.scale',
        6.0,
        polynomial_bank,
    ),
    'structure': Removal(
        'other.atom_site.A.adp_iso',
        'phase.atom_site.A.adp_iso',
        1.3,
        lambda project: project.structures.remove('other'),
        lambda project: unlink_everywhere(project, 'other'),
    ),
    'atom site': Removal(
        'phase.atom_site.A.adp_iso',
        'phase.atom_site.B.adp_iso',
        0.6,
        lambda project: project.structures['phase'].atom_sites.remove('A'),
    ),
    'phase': Removal(
        'bank.linked_structure.other.scale',
        'bank.linked_structure.phase.scale',
        0.8,
        lambda project: project.experiments['bank'].linked_structures.remove('other'),
    ),
    'texture row': Removal(
        'bank.preferred_orientation.other.march_r',
        'bank.linked_structure.phase.scale',
        1.6,
        lambda project: project.experiments['bank'].preferred_orientation.remove('other'),
    ),
    'background type': Removal(
        'bank.background.left.intensity',
        'bank.linked_structure.phase.scale',
        6.0,
        lambda project: setattr(project.experiments['bank'].background, 'type', 'chebyshev'),
    ),
}


@pytest.mark.parametrize('case', REMOVALS.values(), ids=REMOVALS.keys())
def test_what_leaves_takes_its_names_and_leaves_the_others(tmp_path, case):
    # `length_a` is used by a constraint that goes and by one that stays.
    aliases = {
        'goes': case.gone,
        'follows': case.follower,
        'length_a': 'phase.cell.length_a',
        'length_b': 'phase.cell.length_b',
    }
    constraints = {'with_it': 'follows = 2*goes + 0*length_a', 'without_it': 'length_b = length_a'}
    project = edi.Project.load(projects.small(tmp_path / 'small', aliases, constraints))
    follower = project.analysis.aliases['follows'].param
    if case.prepare:
        case.prepare(project)
    project.calculate()
    assert follower.value == pytest.approx(case.value, abs=1e-12), 'the constraint sets its side'
    assert follower.user_constrained, 'the constraint holds before the removal'
    before = state(follower)

    text = told(lambda: case.act(project))

    assert named(text, aliases, constraints) == {'goes', 'with_it'}, (
        'the warning names what went along and nothing else: ' + text
    )
    left = (
        {name: aliases[name] for name in ('follows', 'length_a', 'length_b')},
        {'without_it': constraints['without_it']},
    )
    assert rows(project) == left, 'only the alias of what went and its constraint are gone'
    assert state(follower) == before, 'the parameter that stays keeps value, s.u. and Free box'
    assert not follower.free, 'it does not become free'
    assert not follower.user_constrained, 'nothing sets it any more'
    length_b = project.analysis.aliases['length_b'].param
    assert length_b.user_constrained, 'the other constraint still holds'

    project.calculate()
    saved = reopened(project, tmp_path / 'saved')
    assert rows(saved) == left, 'the saved project opens with the names that stay'
    saved.calculate()


def test_a_removed_moment_takes_its_names_along(tmp_path):
    folder = tmp_path / 'ceb6'
    shutil.copytree(projects.EXAMPLES / 'pd-neut-cwl_ceb6-d20/project', folder)
    project = edi.Project.load(folder)
    moments = project.structures['ceb6_55_360'].atom_site_moment
    project.analysis.aliases.create(id='goes', param=moments['Ce_1'].crystalaxis_y)
    project.analysis.aliases.create(id='stays', param=moments['Ce_2'].crystalaxis_y)
    aliases, constraints = rows(project)
    stays = moments['Ce_2'].crystalaxis_y
    before = state(stays)

    text = told(lambda: moments.remove('Ce_1'))

    assert named(text, aliases, {}) == {'goes'}, 'the warning names the alias that went: ' + text
    left = {name: target for name, target in aliases.items() if name != 'goes'}
    assert rows(project) == (left, constraints), 'every other name stays'
    assert state(stays) == before, 'the moment that stays keeps its value, s.u. and Free box'


def test_a_removal_that_touches_no_name_says_nothing_about_names(tmp_path):
    aliases = {'length_a': 'phase.cell.length_a', 'length_b': 'phase.cell.length_b'}
    constraints = {'tie': 'length_b = length_a'}
    project = edi.Project.load(projects.small(tmp_path / 'small', aliases, constraints))

    text = told(lambda: project.experiments.remove('twin'))

    assert not text, 'nothing went along, so there is nothing to say'
    assert rows(project) == (aliases, constraints), 'every row stays'


@pytest.mark.parametrize('spelling', ['long', 'short'])
def test_an_experiment_takes_its_names_in_either_spelling(tmp_path, spelling):
    # An alias may leave out the category of an experiment's parameter.
    name = {'long': '{}.instrument_profile.asym_bb_a0', 'short': '{}.asym_bb_a0'}[spelling]
    aliases = {'neutron': name.format('d1a'), 'xray': name.format('lab')}
    constraints = {'tie': 'neutron = xray'}
    project = edi.Project.load(projects.pbso4(tmp_path / 'pbso4', aliases, constraints))

    text = told(lambda: project.experiments.remove('d1a'))

    assert named(text, aliases, constraints) == {'neutron', 'tie'}, (
        'the warning names both rows in either spelling: ' + text
    )
    assert list(project.analysis.aliases.names) == ['xray'], 'only the other alias is left'
    project.calculate()
    saved = reopened(project, tmp_path / 'saved')
    assert list(saved.analysis.aliases.names) == ['xray'], 'the alias that stays is found again'
    saved.calculate()


def test_an_alias_is_still_found_when_one_structure_is_left(tmp_path):
    # With two structures this spelling names the structure; with one it leaves it out.
    aliases = {
        'site_a': 'structure.phase.A.adp_iso',
        'site_b': 'structure.phase.B.adp_iso',
        'goes': 'structure.other.A.adp_iso',
    }
    constraints = {'tie': 'site_b = 2*site_a'}
    project = edi.Project.load(projects.small(tmp_path / 'small', aliases, constraints))
    project.calculate()
    unlink_everywhere(project, 'other')

    text = told(lambda: project.structures.remove('other'))

    assert named(text, aliases, constraints) == {'goes'}, 'one alias goes: ' + text
    for held, when in (
        (project, 'after the removal'),
        (reopened(project, tmp_path / 'saved'), 'after saving and opening'),
    ):
        assert set(held.analysis.aliases.names) == {'site_a', 'site_b'}, f'both stay {when}'
        sites = held.structures['phase'].atom_sites
        sites['A'].adp_iso.value = 0.45
        held.calculate()
        assert sites['B'].adp_iso.value == pytest.approx(0.9, abs=1e-12), f'the tie holds {when}'


def scale_of(project):
    return project.experiments[0].linked_structures[0].scale


def extinct(project):
    extinction = project.experiments[0].extinction
    extinction.type = 'becker-coppens-type-1'
    return project.experiments[0].extinction.mosaic_spread


def anisotropic(project):
    sites = project.structures['phase'].atom_sites
    sites['A'].adp_type = 'Bani'
    return project.structures['phase'].atom_site_aniso['A'].adp_11


def rough(project):
    project.experiments[0].surface_roughness_type = 'suortti'
    return project.experiments[0].surface_roughness.suortti_a


def absorbing(project):
    project.experiments[0].absorption.type = 'cylinder-hewat'
    return project.experiments[0].absorption.mu_r


def lorentzian(project):
    return project.experiments[0].instrument_profile.broad_lorentz_x


# The project, what gives the value only the old model has, and the switch to the new one.
SWITCHES = {
    'peak profile': (
        None,
        lorentzian,
        lambda project: setattr(project.experiments[0].peak_profile, 'function', 'cwl_gaussian'),
    ),
    'absorption': (
        None,
        absorbing,
        lambda project: setattr(project.experiments[0].absorption, 'type', 'none'),
    ),
    'surface roughness': (
        'pd-xray-cwl_pbso4-lab',
        rough,
        lambda project: setattr(project.experiments[0], 'surface_roughness_type', 'none'),
    ),
    'extinction': (
        'sc-neut-cwl_pr2nio4-5c2',
        extinct,
        lambda project: setattr(project.experiments[0].extinction, 'type', 'none'),
    ),
    'displacement type': (
        None,
        anisotropic,
        lambda project: setattr(project.structures['phase'].atom_sites['A'], 'adp_type', 'Biso'),
    ),
}


@pytest.mark.parametrize(('example', 'value', 'switch'), SWITCHES.values(), ids=SWITCHES.keys())
def test_another_model_takes_the_names_only_the_old_one_had(tmp_path, example, value, switch):
    folder = tmp_path / 'project'
    if example:
        projects.example(folder, example)
    else:
        projects.crystal(folder, {'width': 'bank.instrument_profile.broad_gauss_w'}, {})
    project = edi.Project.load(folder)
    before = rows(project)
    going = value(project)
    going.value = 0.25
    analysis = project.analysis
    analysis.aliases.create(id='goes', param=going)
    analysis.aliases.create(id='follows', param=scale_of(project))
    follows = analysis.aliases['follows'].parameter_unique_name
    analysis.constraints.create(expression='follows = 2*goes', id='with_it')
    project.calculate()
    assert scale_of(project).value == pytest.approx(0.5, abs=1e-12), 'the old model sets the scale'
    scale = state(scale_of(project))

    text = told(lambda: switch(project))

    assert named(text, {'goes': 0, 'follows': 0}, {'with_it': 'follows = 2*goes'}) == {
        'goes',
        'with_it',
    }, 'the warning names the alias and the constraint of the old model: ' + text
    assert rows(project) == ({**before[0], 'follows': follows}, before[1]), (
        'every name on a value both models have stays'
    )
    assert state(scale_of(project)) == scale, 'the scale keeps its value, s.u. and Free box'
    assert not scale_of(project).user_constrained, 'nothing sets the scale any more'
    project.calculate()
    edi.Project.load(reopened_folder(project, tmp_path / 'saved')).calculate()


def reopened_folder(project, folder):
    project.save_as(str(folder))
    return folder


REFUSALS = {
    'no such experiment': lambda project: project.experiments.remove('none'),
    'no such structure': lambda project: project.structures.remove('none'),
    'a structure still linked': lambda project: project.structures.remove('other'),
    'no such atom': lambda project: project.structures['other'].atom_sites.remove('none'),
    'no such phase': lambda project: project.experiments['bank'].linked_structures.remove('none'),
    'no such background': lambda project: setattr(
        project.experiments['bank'].background, 'type', 'none'
    ),
    'no such peak profile': lambda project: setattr(
        project.experiments['bank'].peak_profile, 'function', 'none'
    ),
}


@pytest.mark.parametrize('action', REFUSALS.values(), ids=REFUSALS.keys())
def test_a_refused_removal_leaves_every_name(tmp_path, action):
    aliases = {
        'site': 'other.atom_site.A.adp_iso',
        'scale': 'bank.linked_structure.other.scale',
        'point': 'bank.background.left.intensity',
    }
    constraints = {'tie': 'scale = 2*site'}
    project = edi.Project.load(projects.small(tmp_path / 'small', aliases, constraints))
    project.calculate()
    bank = states(project.experiments['bank'])

    refused = []

    def attempt():
        try:
            action(project)
        except (KeyError, ValueError) as refusal:
            refused.append(refusal)

    text = told(attempt)

    assert refused, 'the removal is refused'
    assert not named(text, aliases, constraints), 'nothing went, so no name is said to: ' + text
    assert rows(project) == (aliases, constraints), 'a refused removal leaves the rows unchanged'
    assert states(project.experiments['bank']) == bank, 'and every value'


def test_two_constraints_with_one_expression_go_together(tmp_path):
    aliases = {
        'goes': 'twin.linked_structure.phase.scale',
        'follows': 'bank.linked_structure.phase.scale',
    }
    folder = projects.small(tmp_path / 'small', aliases, {})
    analysis = folder / 'analysis/analysis.edi'
    analysis.write_text(
        analysis.read_text(encoding='utf-8')
        + '\nloop_\n_constraint.id\n_constraint.expression\n_constraint.enabled\n'
        + 'first "follows = 2*goes" true\nsecond "follows = 2*goes" false\n',
        encoding='utf-8',
    )
    project = edi.Project.load(folder)
    assert len(project.analysis.constraints) == 2, 'one of the two equal constraints is off'

    text = told(lambda: project.experiments.remove('twin'))

    assert 'follows = 2*goes' in text or {'first', 'second'} <= set(re.findall(r'\w+', text)), (
        'the warning names the constraints: ' + text
    )
    assert rows(project) == ({'follows': aliases['follows']}, {}), 'both constraints go'
    project.calculate()


@pytest.mark.parametrize(
    ('two', 'one'),
    [
        ('{}.atom_site.A.adp_iso', 'phase.atom_site.A.adp_iso'),
        ('structure.{}.A.adp_iso', 'structure.A.adp_iso'),
    ],
    ids=['full', 'short'],
)
def test_an_alias_never_reads_the_structure_that_replaced_its_own(tmp_path, two, one):
    # The new structure has an atom of the same name, with another value: 0.65 and not 0.3.
    project = edi.Project.load(projects.crystal(tmp_path / 'one', {'site': one}, {}))
    both = edi.Project.load(projects.small(tmp_path / 'both', {'site': two.format('other')}, {}))
    other = both.structures['other']
    unlink_everywhere(both, 'other')
    told(lambda: both.structures.remove('other'))
    assert not len(both.analysis.aliases), 'the alias of the structure that left went with it'

    project.structures.add(other)
    project.experiments['bank'].linked_structures.create(structure_id='other', scale=0.4)
    project.experiments['bank'].linked_structures.remove('phase')
    text = told(lambda: project.structures.remove('phase'))

    assert named(text, {'site': 0}, {}) == {'site'}, 'the alias goes with its structure: ' + text
    assert not len(project.analysis.aliases), 'no alias is left to read the new structure'
    project.calculate()
    saved = reopened(project, tmp_path / 'saved')
    assert not len(saved.analysis.aliases), 'none comes back on opening'


def test_a_removal_after_a_rename_takes_the_aliases_under_the_new_names(tmp_path):
    aliases = {
        'twin_scale': 'twin.linked_structure.phase.scale',
        'other_a': 'other.atom_site.A.adp_iso',
        'phase_a': 'phase.atom_site.A.adp_iso',
        'phase_b': 'phase.atom_site.B.adp_iso',
        'bank_scale': 'bank.linked_structure.phase.scale',
    }
    project = edi.Project.load(projects.small(tmp_path / 'small', aliases, {}))
    project.experiments['twin'].name = 'second'
    project.experiments['bank'].name = 'twin'
    project.structures['other'].name = 'impurity'
    project.structures['phase'].atom_sites['A'].id = 'La1'

    def goes(action, name):
        text = told(action)
        assert named(text, aliases, {}) == {name}, f'only {name} goes: ' + text
        del aliases[name]
        assert set(project.analysis.aliases.names) == set(aliases), f'{name} is gone'

    goes(lambda: project.experiments.remove('second'), 'twin_scale')
    unlink_everywhere(project, 'impurity')
    goes(lambda: project.structures.remove('impurity'), 'other_a')
    goes(lambda: project.structures['phase'].atom_sites.remove('La1'), 'phase_a')
    assert rows(project)[0] == {
        'phase_b': 'phase.atom_site.B.adp_iso',
        'bank_scale': 'twin.linked_structure.phase.scale',
    }, 'the others name what they did, as it is called now'
    project.calculate()


@pytest.fixture(scope='module')
def work(tmp_path_factory):
    """Counts the memory blocks of one removal or one edit of a value in a large project."""
    compiler = shutil.which('cc')
    assert compiler, 'the block counter needs the C compiler'
    folder = tmp_path_factory.mktemp('work')
    source = projects.EXAMPLES.parent / 'removed_names'
    library = folder / 'allocations.so'
    subprocess.run(
        [compiler, '-shared', '-fPIC', source / 'allocations.c', '-o', library, '-ldl'],
        check=True,
        timeout=20,
    )

    def count(action, aliases):
        root = folder / f'{action}-{len(aliases)}'
        result = subprocess.run(
            [sys.executable, source / 'count_work.py', projects.large(root, aliases, {}), action],
            env={**os.environ, 'LD_PRELOAD': str(library)},
            capture_output=True,
            text=True,
            check=False,
            timeout=60,
        )
        assert result.returncode == 0, f'the {action} runs: ' + result.stderr
        answer = json.loads(result.stdout.splitlines()[-1])
        assert answer['parameters'] > 3000, 'the project has a few thousand parameters'
        assert answer['blocks'] > 0, 'the counter counts'
        return answer

    return count


def point_aliases(count):
    """Aliases of background points, every second one in the bank that is removed."""
    return {
        f'point_{i}': f'{("twin", "bank")[i % 2]}.background.p{i}.intensity' for i in range(count)
    }


@pytest.mark.skipif(sys.platform != 'linux', reason='the block counter replaces malloc on Linux')
def test_the_work_of_a_removal_does_not_grow_with_the_aliases(work):
    # The first alias costs a removal about a millisecond; more must add nothing.
    one, hundred = work('removal', point_aliases(1)), work('removal', point_aliases(100))
    assert (one['aliases'], hundred['aliases']) == (0, 50), 'the aliases of the removed bank go'
    assert hundred['blocks'] <= 1.2 * one['blocks'], (
        f'{hundred["blocks"]} blocks with a hundred aliases, {one["blocks"]} with one'
    )


@pytest.mark.skipif(sys.platform != 'linux', reason='the block counter replaces malloc on Linux')
def test_an_edit_of_a_value_does_no_more_work_with_aliases(work):
    none, hundred = work('value', {}), work('value', point_aliases(100))
    assert hundred['aliases'] == 100, 'an edit of a value leaves every alias'
    assert hundred['blocks'] <= none['blocks'], (
        f'{hundred["blocks"]} blocks with a hundred aliases, {none["blocks"]} without'
    )


def bank_of(project):
    return project.experiments['bank']


KEEPING = {
    'flag': lambda project: setattr(
        bank_of(project).linked_structures['phase'].scale, 'free', True
    ),
    'text': lambda project: setattr(
        project.structures['phase'].atom_sites['A'], 'type_symbol', 'Fe'
    ),
    'choice': lambda project: setattr(
        bank_of(project).peak_profile, 'function', 'cwl_tch_pseudo_voigt_fcj'
    ),
    'choice of the same': lambda project: setattr(
        bank_of(project).background, 'type', 'line-segment'
    ),
}


@pytest.mark.parametrize('action', KEEPING.values(), ids=KEEPING.keys())
def test_an_edit_that_removes_nothing_leaves_the_names_as_they_were_written(tmp_path, action):
    aliases = {
        'b_last': 'other.atom_site.A.adp_iso',
        'a_first': 'bank.broad_gauss_w',
        'point': 'bank.background.left',
    }
    folder = projects.small(
        tmp_path / 'small', aliases, {'z': 'a_first = 0.125', 'y': 'point = 3'}
    )
    project = edi.Project.load(folder)
    project.save_as(str(tmp_path / 'before'))
    names = (tmp_path / 'before/analysis/analysis.edi').read_bytes()

    text = told(lambda: action(project))

    assert not named(text, aliases, {'z': 'a_first = 0.125'}), 'no name is said to go: ' + text
    project.save_as(str(tmp_path / 'after'))
    assert (tmp_path / 'after/analysis/analysis.edi').read_bytes() == names, (
        'the aliases and constraints are saved as before, byte for byte'
    )


def test_a_short_alias_gets_its_full_name_when_a_second_block_is_added(tmp_path):
    donor = edi.Project.load(projects.small(tmp_path / 'donor', {}, {}))
    other, twin = donor.structures['other'], donor.experiments['twin']
    unlink_everywhere(donor, 'other')
    donor.experiments.remove('twin')
    donor.structures.remove('other')
    aliases = {'site': 'structure.A.adp_iso', 'width': 'bank.broad_gauss_w'}
    constraints = {'held': 'site = 0.5', 'kept': 'width = 0.125'}
    project = edi.Project.load(projects.crystal(tmp_path / 'one', aliases, constraints))

    project.structures.add(other)
    assert rows(project) == (
        {'site': 'phase.atom_site.A.adp_iso', 'width': aliases['width']},
        constraints,
    ), 'the short name could now mean either structure, so it is written in full'
    project.experiments.add(twin)
    project.calculate()

    saved = reopened(project, tmp_path / 'saved')
    for read in (project, saved):
        assert read.structures['phase'].atom_sites['A'].adp_iso.value == 0.5, (
            'the alias sets its own'
        )
        assert read.structures['other'].atom_sites['A'].adp_iso.value != 0.5, (
            'and no other structure'
        )
        widths = [
            read.experiments[name].instrument_profile.broad_gauss_w for name in ('bank', 'twin')
        ]
        assert widths[0].value == 0.125, 'the width of the bank follows its constraint'
        assert widths[1].value != 0.125, 'that of the added bank does not'


@pytest.mark.parametrize('boxes', ['ticked', 'unticked'])
@pytest.mark.parametrize('kind', projects.AUTO_FIT)
def test_auto_fit_keeps_the_constraints_of_the_user(tmp_path, kind, boxes):
    folder = projects.auto_fit(tmp_path / f'{kind}-{boxes}', kind, ticked=boxes == 'ticked')
    project = edi.Project.load(folder)
    aliases, constraints = rows(project)
    if kind == 'powder':
        bank = project.experiments[0]
        source, ratio = bank.background[0].intensity, 500
        followers = [(bank.background[1].intensity, 1), (bank.absorption.mu_r, ratio)]
    else:
        extinction = project.experiments[0].extinction
        source, followers = extinction.domain_radius, [(extinction.crystal_radius, 1000)]
    start = source.value

    report = project.fit_sequence()

    assert report['status'] == 'completed', 'Auto fit completes'
    assert source.value != start, 'the value the others follow is fitted'
    after = rows(project)
    # Auto fit may add a tie of its own, such as one B for two atoms of a site.
    assert {name: after[0].get(name) for name in aliases} == aliases, 'every alias stays'
    assert {name: after[1].get(name) for name in constraints} == constraints, (
        'every constraint stays'
    )
    for value, divisor in followers:
        assert value.value == pytest.approx(source.value / divisor, rel=1e-12), (
            'the constraint still sets its value'
        )
        assert value.user_constrained, 'which is not fitted by itself'
