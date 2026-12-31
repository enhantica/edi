"""The assistant answers the ordinary save dialog when creating a project."""

import json

import pytest

from tests.system.py import test_e11_t5_dev_native_integration as native

frozen_actor_probe = native.frozen_actor_probe
EDIT = 'An edit that must survive the assistant project replacement request.'
WITNESS = 'contentItem.children.find(o => o.objectName === "replacementSaveWitness")'


@pytest.fixture(scope='module')
def replacements(request, tmp_path_factory, frozen_actor_probe):
    selected = {
        (node.callspec.params['saved'], node.callspec.params['show_actions'])
        for node in request.session.items
        if node.module is request.module
    }
    results = {}
    for shown in (False, True):
        cases = [saved for saved in (True, False) if (saved, shown) in selected]
        if cases:
            root = tmp_path_factory.mktemp('assistant-project-replacement')
            results.update(observe_mode(root, shown, cases, frozen_actor_probe))
    return results


def observe_mode(root, shown, saved_cases, frozen_actor_probe):
    lifecycle = native.main_actor.__wrapped__(root, frozen_actor_probe)
    create = next(lifecycle)
    try:
        actor = create([], show_actions=shown)
        assert native.qml(
            actor,
            """(function() {
                const witness = Qt.createQmlObject(
                    'import QtQuick; Item { objectName: "replacementSaveWitness"; '
                        + 'property var answers: [] }',
                    contentItem);
                unsavedChanges.aboutToShow.connect(() => witness.answers.push("shown"));
                unsavedChanges.accepted.connect(() => witness.answers.push("accepted"));
                unsavedChanges.rejected.connect(() => witness.answers.push("rejected"));
                return true;
            })()""",
        ), 'Observe the actual ordinary save dialog in the shared application window'
        return {
            (saved, shown): observe_replacement(actor, root, saved, shown) for saved in saved_cases
        }
    finally:
        next(lifecycle, None)


def observe_replacement(actor, root, saved, shown):
    actor.command('close_project')
    new_name = 'replace_' + ('saved' if saved else 'untitled') + ('_shown' if shown else '_quiet')
    project_file = None
    if saved:
        original = native.copied_estimate_project(root / new_name, overrides=False)
        assert actor.command('open', path=str(original))['reply']['opened'], (
            'The replacement starts from a genuine saved project'
        )
        project_file = original / 'project.edi'
        assert EDIT not in project_file.read_text(), 'The edited text has yet to reach the file'
    else:
        assert actor.command('create', name='never_saved')['reply']['created'], (
            'The cancellation case starts with a real untitled project'
        )
        assert not actor.last['ui']['project']['path'], 'The original has never been saved'

    actor.until(lambda row: not row['ui']['project']['calculating'])
    native.qml(actor, 'Session.project.description = ' + json.dumps(EDIT))
    assert native.qml(actor, 'Session.project.modified'), 'The original has an unsaved edit'
    assert native.qml(actor, 'Session.needsSaveAs') is not saved, (
        'Only the never-saved original needs a first save destination'
    )
    generation = native.qml(actor, 'Session.projectGeneration()')
    actor.connect()
    actor.until(lambda row: row['ui']['connected'] and row['ui']['state'] == 'idle')
    native.qml(actor, WITNESS + '.answers = []')
    prior = len(actor.responses())
    actor.append_turn([native.tool_call('create_project', new_name, name=new_name)])
    actor.request(f'Please create a new project called {new_name}.')
    actor.until(
        lambda row: len(actor.responses()) > prior and row['ui']['state'] == 'idle',
        visible_progress=shown,
    )
    responses = actor.responses()[prior:]
    assert len(responses) == 1, 'One assistant Create call settles with exactly one result'
    return {
        'result': responses[0]['result'],
        'answers': native.qml(actor, WITNESS + '.answers'),
        'project': actor.last['ui']['project'],
        'new_name': new_name,
        'saved_edit': project_file is not None and EDIT in project_file.read_text(),
        'same_original': native.qml(actor, 'Session.projectGeneration()') == generation,
        'live_edit': native.qml(actor, 'Session.project.description'),
    }


@pytest.mark.parametrize('saved', [True, False], ids=['saved', 'never_saved'])
@pytest.mark.parametrize('show_actions', [False, True], ids=['quiet', 'shown'])
def test_assistant_answers_project_replacement_dialog(replacements, saved, show_actions):
    observed = replacements[saved, show_actions]
    result = observed['result']
    project = observed['project']
    if saved:
        assert observed['answers'] == ['shown', 'accepted'], (
            'The assistant accepts the original Save dialog itself'
        )
        assert result['success'] and project and project['name'] == observed['new_name'], (
            'A successful save lets the assistant adopt the requested project'
        )
        assert observed['saved_edit'], 'The original project receives the edit in place'
    else:
        assert observed['answers'] == ['shown', 'rejected'], (
            'The assistant cancels the original Save dialog itself'
        )
        assert not result['success'], 'Cancellation refuses the requested replacement'
        reason = json.loads(result['contentItems'][0]['text'])['message'].casefold()
        assert 'saved' in reason and 'save' in reason and 'first' in reason, (
            'The refusal explains that the open project needs to be saved first'
        )
        assert project and observed['same_original'] and not project['path'], (
            'Cancellation leaves the same project open without silently saving it'
        )
        assert observed['live_edit'] == EDIT, 'Cancellation preserves the unsaved work'
