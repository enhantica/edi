"""The tables of an experiment in the report hold the phases that take part, and no other."""

import json

import edi
import pytest

from tests.fixtures.disabled_projection.project import PHASES, materialize

ABOUT_PHASES = {'linked_structure', 'preferred_orientation', 'microstructure'}


def tables(project):
    document = json.loads(project.report.model(excluded=['charts', 'reflections']).to_json())
    (experiment,) = document['experiments']
    return {section['id']: json.dumps(section) for section in experiment['categories']}


@pytest.mark.parametrize('active', ['obsidian', 'saffron'])
@pytest.mark.parametrize('size', ['isotropic', 'ellipsoid', 'shape'])
def test_the_report_lists_only_the_phases_that_take_part(tmp_path, active, size):
    materialize(tmp_path / 'project', active=active)
    project = edi.Project.load(tmp_path / 'project')
    for row in project.experiment.microstructure:
        row.size_model = size
        row.strain_model = 'stephens'
    sections = tables(project)
    about = {name for name in sections if name.startswith(tuple(ABOUT_PHASES))}
    assert about >= ABOUT_PHASES, f'The report has the tables of every phase term: {set(sections)}'
    for name in about:
        assert active in sections[name], f'{name} lists the phase that takes part'
    off = [phase for phase in PHASES if phase != active]
    named = {name: [phase for phase in off if phase in text] for name, text in sections.items()}
    assert not any(named.values()), f'No table lists a phase that is switched off: {named}'
