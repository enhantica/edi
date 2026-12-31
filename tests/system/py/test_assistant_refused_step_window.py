# SPDX-License-Identifier: BSD-3-Clause
"""A refused step of the assistant opens no error window; one of the user does."""

import json
import shutil

import pytest

from tests.system.py.test_e11_t5_dev_native_integration import (  # noqa: F401 - pytest fixtures
    ROOT,
    control_expression,
    frozen_actor_probe,
    main_actor,
    point_rows,
    qml,
    tool_call,
    wait_positive_tab,
)

FIXTURES = ROOT / 'tests/fixtures'
PATTERN = FIXTURES / 'background_estimate/meas-lbco-hrpt.xye'
STRUCTURE = FIXTURES / 'dictionary_display/published_cod_9008506.cif'
WINDOWS = """(function(){
  let root = window.contentItem;
  while (root.parent) root = root.parent;
  const open = [];
  for (const layer of root.children)
    if (String(layer).includes("Overlay"))
      for (const item of layer.children)
        if (item.visible && item.objectName === "ErrorDialog") open.push(item);
  return open.length;
})()"""


def users(actor):
    actor.command('inspect')
    return sum(row.get('kind') == 'user' for row in actor.last['ui']['messages'])


def step(actor, count, tool, **arguments):
    call = tool_call(tool, f'step-{count}', **arguments)
    if count == 1:
        actor.configure_turns([[call]])
    else:
        actor.append_turn([call])
    actor.request(f'Next: {tool}')
    actor.until(lambda row: len(actor.responses()) == count and row['ui']['state'] == 'idle')
    actor.until(lambda row: not row['ui']['project']['calculating'])
    return actor.responses()[-1]['result']


@pytest.fixture
def refused(main_actor):  # noqa: F811 - the pytest fixture
    actor = main_actor([[]], show_actions=False)
    actor.connect()
    wait_positive_tab(actor, 'assistant.files.add')
    actor.command('click', name='assistant.files.add')
    chooser = 'testAppObjects.snapshot().find(o => o.objectName === "assistant.files.dialog")'
    token_expression = (
        f'(function(){{const dialog={chooser};'
        'return dialog?.visible && dialog.original === Session.assistant'
        ' && dialog.original.connected'
        ' ? dialog.requestId : "";})()'
    )
    actor.until(lambda _row: bool(qml(actor, token_expression)))
    token = qml(actor, token_expression)
    assert token, 'The open Add Files chooser still owns a live selection for this conversation'
    answer = actor.command('selected_add', token=token, paths=[str(STRUCTURE), str(PATTERN)])[
        'reply'
    ]
    assert answer['added'], (
        f'Both files must be attached. Chooser token={token!r}, '
        f'error={qml(actor, "Session.assistant.lastError")!r}, answer={answer!r}'
    )
    actor.until(lambda _row: not qml(actor, f'({chooser})?.visible ?? false'))
    # The native chooser returns to the application. Synthetic actor clicks do not raise a window.
    qml(actor, '(function(){raise();requestActivate();return true;})()')
    actor.until(lambda _row: qml(actor, 'active'))
    files = {row['name']: row['id'] for row in actor.last['ui']['selected_files']}
    for count, (tool, arguments) in enumerate(
        (
            ('create_project', {'name': 'steps', 'title': 'Steps'}),
            ('load_structure', {'file_id': files[STRUCTURE.name]}),
            ('create_experiment', {}),
        ),
        1,
    ):
        assert step(actor, count, tool, **arguments)['success'], f'{tool} must work'
    dataset = json.loads(actor.last['ui']['context'])['datasets'][0]['id']
    answer = step(actor, 4, 'load_data', experiment=dataset, file_id=files[PATTERN.name])
    text = answer['contentItems'][0]['text']
    assert not answer['success'] and 'is not known for this experiment' in text, (
        f'Loading data before the wavelength is set must be refused, with the reason: {text}'
    )
    return actor


@pytest.mark.parametrize('way', ['press', 'enter'])
def test_the_next_message_goes_out_after_a_refused_step(refused, way):
    actor = refused
    assert qml(actor, WINDOWS) == 0, (
        'The refusal is in the answer to the assistant, so no error window may open'
    )
    before = users(actor)
    box = control_expression('assistant.composer')
    actor.append_turn([])
    qml(actor, f'(function(){{{box}.text = "go on"; return true;}})()')
    wait_positive_tab(actor, 'assistant.send')
    if way == 'press':
        actor.command('click', name='assistant.send')
    else:
        actor.command('click', name='assistant.composer')
        actor.until(lambda _row: qml(actor, f'{box}.activeFocus'))
        actor.command('manual_key', key='return')
    actor.until(lambda row: sum(m.get('kind') == 'user' for m in row['ui']['messages']) > before)
    assert users(actor) == before + 1, 'The first attempt must send the message'
    assert not qml(actor, f'{box}.text'), 'A sent message leaves the box'


def test_a_refused_step_of_the_user_still_opens_the_window(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor = main_actor([[]], show_actions=False)
    project = tmp_path / 'project'
    shutil.copytree(FIXTURES / 'constraint_expressions/project', project)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    broken = tmp_path / 'broken.cif'
    broken.write_text('data_x\nloop_\n_atom_site.label\n', encoding='utf-8')
    assert qml(actor, WINDOWS) == 0, 'No window may be open before the step'
    loaded = qml(actor, f'Session.project.loadStructure({json.dumps(broken.as_uri())})')
    assert not loaded, 'The broken file must be refused'
    actor.until(lambda _row: qml(actor, WINDOWS) == 1)


def test_a_step_taken_back_after_its_answer_still_opens_the_window(main_actor, tmp_path):  # noqa: F811 - the pytest fixture
    actor = main_actor([[]], show_actions=False)
    project = tmp_path / 'project'
    shutil.copytree(FIXTURES / 'constraint_expressions/project', project)
    assert actor.command('open', path=str(project))['reply']['opened'], 'The project must open'
    actor.until(lambda row: not row['ui']['project']['calculating'])
    path = 'experiment.instrument_profile.broad_gauss_w'
    actor.connect()
    # A negative width is a number the field takes, but no peak can be calculated with it.
    answer = step(actor, 1, 'set_parameters', values=[{'path': path, 'value': -500.0}])
    assert answer['success'], 'The change is answered before the pattern is calculated'
    actor.until(lambda _row: qml(actor, WINDOWS) == 1)
    assert 'The change was undone' in qml(actor, 'Session.lastError'), (
        'The window must say that the change went back, as the answer did not'
    )


def refused_load_inputs(tmp_path):
    project = tmp_path / 'project'
    shutil.copytree(FIXTURES / 'excluded_display/cw', project)
    experiment = project / 'experiments/pattern.edi'
    text = experiment.read_text(encoding='ascii')
    header, data = text.split('loop_\n_data.two_theta\n', 1)
    original_offset = '_instrument.calib_twotheta_offset 0.29'
    assert data and original_offset in header, 'The fixture has measured rows and a known offset'
    experiment.write_text(
        header.replace(original_offset, '_instrument.calib_twotheta_offset 5')
        + '_data_range.two_theta_min 10\n'
        '_data_range.two_theta_max 90\n'
        '_data_range.two_theta_step 0.5\n',
        encoding='ascii',
    )
    source = tmp_path / 'low-angle.xye'
    source.write_text('1.5 60 1\n2.25 90 2\n4.125 110 3\n', encoding='ascii')
    return project, source


def load_notices(actor):
    return qml(
        actor,
        """(function() {
            const model = Session.loadWarnings;
            return Array.from({length: model.count}, (_, i) => model.text(i, "message"));
        })()""",
    )


def test_assistant_load_rollback_is_visible(main_actor, tmp_path):  # noqa: F811
    actor = main_actor([[]], show_actions=False)
    project, source = refused_load_inputs(tmp_path)
    assert actor.command('open', path=str(project))['reply']['opened'], (
        'The valid simulation opens before the assistant acts'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    assert qml(actor, 'Session.project.currentExperiment.calculationOnly'), (
        'The valid opening simulation has no measured data'
    )
    original_background = point_rows(actor)
    assert [(row['position'], row['intensity']) for row in original_background] == [
        (10, 40),
        (90, 80),
    ], 'The open simulation contains the two old background anchors from the input'
    message_count = len(load_notices(actor))
    offset = (
        'Session.project.currentExperiment.instrument'
        '.parameterNamed("calib_twotheta_offset").value'
    )
    assert qml(actor, offset) == 5, 'The offset shifts all chosen observations below zero'
    actor.connect()
    token = qml(actor, 'Session.assistant.beginFileSelection(true)')
    assert actor.command('selected_add', token=token, paths=[str(source)])['reply']['added'], (
        'The assistant takes the genuine, syntactically valid selected file'
    )
    (file,) = actor.last['ui']['selected_files']
    (dataset,) = json.loads(actor.last['ui']['context'])['datasets']
    undo = qml(actor, '[Session.project.canUndo, Session.project.undoLabel]')
    step(actor, 1, 'load_data', experiment=dataset['id'], file_id=file['id'])

    expected = (
        'The data were not loaded, as the pattern cannot be calculated with them: '
        "experiment 'pattern': no point remains to calculate after the excluded regions "
        'and the points the 2theta offset moves outside 0 to 180 degrees'
    )

    def shown(row):
        dialogs = [
            text['display']
            for text in row['ui']['texts']
            if text['visible']
            and text['name'] in {'refusal.dialog.message', 'change.error.message'}
        ]
        latest_message = load_notices(actor)[message_count:][-1:]
        return expected in dialogs or latest_message == [expected]

    actor.until(shown)
    assert shown(actor.command('inspect')), (
        'The visible refusal or the latest Messages entry identifies the exact load rollback'
    )
    assert qml(actor, 'Session.lastError') == expected, (
        'The notice gives the reason from the first calculation for taking back this load'
    )
    assert point_rows(actor) == original_background, (
        'The calculation refusal restores the old background anchors and their flags'
    )
    assert qml(actor, 'Session.project.currentExperiment.calculationOnly'), (
        'The calculation refusal restores the original simulation'
    )
    assert not qml(actor, 'Session.project.currentExperiment.dataFile'), (
        'The unsuccessful load leaves no input file on the original experiment'
    )
    assert qml(actor, '[Session.project.canUndo, Session.project.undoLabel]') == undo, (
        'The reversed load leaves no step in the Undo history'
    )
