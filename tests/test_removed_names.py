"""What names a removed experiment, structure or link goes with it, or refuses the removal."""

import shutil
from pathlib import Path

import easydiffraction as ed
import pytest

EXAMPLE = (
    Path(__file__).parents[1] / 'docs/user/cli/pd-neut-tof_ferrite-austenite-beer_joint/project'
)


@pytest.fixture
def project(tmp_path):
    shutil.copytree(EXAMPLE, tmp_path / 'project')
    loaded = ed.Project.load(str(tmp_path / 'project'))
    analysis = loaded.analysis
    for constraint in list(analysis.constraints):
        analysis.constraints.remove(constraint.id)
    for alias in list(analysis.aliases):
        analysis.aliases.remove(alias.id)
    return loaded


def _shared_width(project):
    bank = project.experiments['expt_n2']
    for phase in ('ferrite', 'austenite'):
        if phase not in bank.microstructure.names:
            bank.microstructure.create(structure_id=phase)
        bank.microstructure[phase].size_model = 'isotropic'
        bank.microstructure[phase].size_lorentz.value = 0.3
    width = bank.microstructure['ferrite'].size_lorentz
    width.shared = True
    return width


def _reopened(project, tmp_path):
    project.save_as(str(tmp_path / 'saved'))
    return ed.Project.load(str(tmp_path / 'saved'))


@pytest.mark.parametrize('verb', ['remove', 'clear'])
def test_a_removed_experiment_takes_its_shared_width_along(project, tmp_path, verb):
    width = _shared_width(project)
    project.analysis.aliases.create(id='width', param=width)
    drop = {
        'remove': lambda: project.experiments.remove('expt_n2'),
        'clear': project.experiments.clear,
    }[verb]
    with pytest.raises(ValueError, match="alias 'width'"):
        drop()
    assert 'expt_n2' in project.experiments
    project.analysis.aliases.remove('width')
    drop()
    project.save_as(str(tmp_path / 'saved'))
    assert 'expt_n2' not in (tmp_path / 'saved/analysis/analysis.edi').read_text()


@pytest.mark.parametrize('verb', ['del', 'remove', 'clear'])
def test_a_linked_structure_stays(project, verb):
    def drop():
        if verb == 'del':
            del project.structures['austenite']
        elif verb == 'remove':
            project.structures.remove('austenite')
        else:
            project.structures.clear()

    with pytest.raises(ValueError, match='is linked by experiment'):
        drop()
    assert set(project.structures.names) == {'austenite', 'ferrite'}


def test_an_unlinked_structure_goes_unless_an_alias_reads_it(project, tmp_path):
    cell = project.structures['austenite'].cell.length_a
    project.analysis.aliases.create(id='edge', param=cell)
    for bank in ('expt_n2', 'expt_s2'):
        project.experiments[bank].linked_structures.remove('austenite')
    with pytest.raises(ValueError, match="alias 'edge'"):
        del project.structures['austenite']
    assert 'austenite' in project.structures.names
    project.analysis.aliases.remove('edge')
    del project.structures['austenite']
    assert _reopened(project, tmp_path).structures.names == ['ferrite']


def test_a_link_with_a_named_scale_stays(project):
    links = project.experiments['expt_n2'].linked_structures
    project.analysis.aliases.create(id='amount', param=links['austenite'].scale)
    with pytest.raises(ValueError, match="alias 'amount'"):
        links.remove('austenite')
    assert 'austenite' in links.names
