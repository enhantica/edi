"""What names a removed experiment, structure or link goes with it, or refuses the removal."""

import shutil
from pathlib import Path

import easydiffraction as ed
import pytest

PROJECTS = Path(__file__).parents[1] / 'tests/fixtures/projects'
EXAMPLE = PROJECTS / 'pd-neut-tof_ferrite-austenite-beer_joint/project'

SCAN = PROJECTS / 'pd-neut-cwl_cosio-d20_scan-3f/project'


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


def test_a_link_with_a_named_extinction_stays(project):
    links = project.experiments['expt_n2'].linked_structures
    links['austenite'].extinction.value = 0.1
    project.analysis.aliases.create(id='dimming', param=links['austenite'].extinction)
    with pytest.raises(ValueError, match="alias 'dimming'"):
        links.remove('austenite')
    assert 'austenite' in links.names


def _shared(project, tmp_path):
    folder = tmp_path / f'names{len(list(tmp_path.iterdir()))}'
    project.save_as(str(folder))
    return (folder / 'analysis/analysis.edi').read_text()


def test_a_scale_not_every_bank_holds_is_shared_no_more(project, tmp_path):
    scale = project.experiments['expt_n2'].linked_structures['austenite'].scale
    scale.shared = True
    assert 'expt_n2.linked_structure.austenite.scale' in _shared(project, tmp_path)
    project.experiments['expt_s2'].linked_structures.remove('austenite')
    assert not scale.shared
    assert 'expt_n2.linked_structure.austenite.scale' not in _shared(project, tmp_path)


def _loose_bank(name):
    source = ed.Project.load(str(EXAMPLE))
    for constraint in list(source.analysis.constraints):
        source.analysis.constraints.remove(constraint.id)
    for alias in list(source.analysis.aliases):
        source.analysis.aliases.remove(alias.id)
    bank = source.experiments['expt_s2']
    source.experiments.remove('expt_s2')
    bank.name = name
    return bank


def test_a_new_list_hands_a_joint_name_on(project):
    project.experiments.add(_loose_bank('third'))
    width = project.experiments['expt_n2'].instrument_profile.broad_gauss_sigma_1
    width.shared = True
    project.analysis.aliases.create(id='width', param=width)
    kept = [project.experiments['expt_s2'], project.experiments['third']]
    project.experiments._assign(kept)
    assert project.experiments.names == ['expt_s2', 'third']
    assert project.analysis.aliases['width'].parameter_unique_name.startswith('expt_s2.')
    assert kept[0].instrument_profile.broad_gauss_sigma_1.shared
    # New objects of the same names hand it on too.
    project.experiments._assign([_loose_bank('third')])
    assert project.analysis.aliases['width'].parameter_unique_name.startswith('third.')


def _single():
    single = ed.Project(name='single')
    structure = ed.StructureFactory.from_scratch(name='ferrite')
    structure.atom_sites.create(id='Fe', type_symbol='Fe', fract_x=0, fract_y=0, fract_z=0)
    single.structure = structure
    single.experiment = ed.ExperimentFactory.from_scratch(name='bank')
    return single


@pytest.mark.parametrize('verb', ['del', 'remove', 'clear', 'list'])
def test_a_blank_link_keeps_the_only_structure(verb):
    single = _single()
    assert not single.experiment.linked_structures[0].structure_id
    other = ed.StructureFactory.from_scratch(name='other')
    drop = {
        'del': lambda: single.structures.__delitem__('ferrite'),
        'remove': lambda: single.structures.remove('ferrite'),
        'clear': single.structures.clear,
        'list': lambda: single.structures._assign([other]),
    }[verb]
    with pytest.raises(ValueError, match="'ferrite' is linked by experiment 'bank'"):
        drop()
    assert single.structures.names == ['ferrite']


def test_another_block_in_ones_place_keeps_the_names_read():
    single = _single()
    single.experiment.instrument.setup_twotheta_bank = 90.0
    angle = single.experiment.instrument.setup_twotheta_bank
    single.analysis.aliases.create(id='angle', param=angle)
    constant = ed.ExperimentFactory.from_scratch(name='bank', beam_mode='constant wavelength')
    with pytest.raises(ValueError, match="alias 'angle'"):
        single.experiment = constant
    assert single.analysis.aliases['angle'].param is not None
    again = ed.ExperimentFactory.from_scratch(name='bank')
    again.instrument.setup_twotheta_bank = 90.0
    single.experiment = again
    single.analysis.aliases.remove('angle')
    single.experiment = constant

    single.analysis.aliases.create(id='x', param=single.structure.atom_sites['Fe'].fract_x)
    bare = ed.StructureFactory.from_scratch(name='ferrite')
    with pytest.raises(ValueError, match="alias 'x'"):
        single.structures.add(bare)
    with pytest.raises(ValueError, match="alias 'x'"):
        single.structure = bare
    assert single.structure.atom_sites.names == ['Fe']


def test_a_refused_list_of_structures_keeps_what_is_shared(tmp_path):
    shutil.copytree(SCAN, tmp_path / 'scan')
    scan = ed.Project.load(str(tmp_path / 'scan'))
    spare = ed.StructureFactory.from_scratch(name='spare')
    scan.structures.add(spare)
    spare.cell.length_a.shared = True
    owner = ed.Project(name='owner')
    taken = ed.StructureFactory.from_scratch(name='taken')
    owner.structures.add(taken)
    before = scan.structures.names
    with pytest.raises(ValueError, match='already belongs to another collection'):
        scan.structures._assign([scan.structures[0], taken])
    assert scan.structures.names == before
    assert spare.cell.length_a.shared
