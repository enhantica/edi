"""Finished assistant steps between replies occupy a single expandable line."""

import json
import re

from tests.system.py import test_e11_t5_dev_native_integration as native

frozen_actor_probe = native.frozen_actor_probe
main_actor = native.main_actor

FIRST_REPLY = 'I will check the saved project and its parameters.'
PDF_HANDOVER = (
    'I inspected the project and read the header for Detector bank B. '
    'PDF export is unavailable through my tools. '
    'Open Report, expand Export, select PDF, then click Save report.'
)
OBSERVE = (
    '(function(action){'
    'const list=testAppObjects.snapshot().find(x=>x.objectName==="assistant.messages");'
    'if(!list||!list.visible)return null;'
    'const items=[list.contentItem], replies=[], buttons=[];'
    'for(let i=0;i<items.length;++i){'
    'const item=items[i];if(!item.visible)continue;'
    'items.push(...item.children);'
    'const y=item.mapToItem(list,0,item.height/2).y;'
    'if(y<0||y>=list.height||item.width<=0||item.height<=0)continue;'
    'if(typeof item.text==="string"&&typeof item.checked!=="boolean")'
    'replies.push({text:item.text,y});'
    'if(item.enabled&&typeof item.click==="function"'
    '&&(item.checkable===true||item.objectName==="assistant.steps.toggle"))'
    'buttons.push({item,y});'
    '}'
    'const first=replies.find(row=>row.text.includes(FIRST));'
    'const last=replies.find(row=>row.text.includes(LAST));'
    'if(!first||!last)return null;'
    'const steps=buttons.filter(row=>first.y<row.y&&row.y<last.y).sort((a,b)=>a.y-b.y);'
    'if(action!==null&&steps[action])steps[action].item.click();'
    'return steps.map(row=>{'
    'const pending=[row.item.contentItem];'
    'let icons=[];'
    'while(pending.length){'
    'const item=pending.pop();'
    'if(!item)continue;'
    'if(item.objectName==="assistant.steps.icons")'
    'icons=item.segments.map(part=>part.icon).filter(Boolean);'
    'pending.push(...item.children);'
    '}'
    'return {caption:row.item.text, y:row.y, icons};'
    '});'
    '})'
)


def step_rows(actor, *, open_row=None, final=native.FINAL):
    expression = OBSERVE.replace('FIRST', json.dumps(FIRST_REPLY)).replace(
        'LAST', json.dumps(final)
    )
    return native.qml(actor, f'{expression}({json.dumps(open_row)})')


def check_pdf_handover(actor, settled, root):
    wire = [json.loads(line) for line in actor.trace.read_text().splitlines()]
    thread = next(row['params'] for row in wire if row.get('method') == 'thread/start')
    assert re.search(
        r'attachment/header portions first.*'
        r'Ask about file interpretation only after a real load failure',
        thread['baseInstructions'],
        re.IGNORECASE,
    ), 'The actual provider instructions put reading the attachment header ahead of asking'
    assert 'Do every part of the request that can be done' in thread['developerInstructions'], (
        'The delivered project-assistance skill tells the provider to finish the available work'
    )
    assert PDF_HANDOVER in json.dumps(settled['ui']['messages'], ensure_ascii=False), (
        'The transcript preserves the scripted report of completed work and the exact PDF controls'
    )
    assert not any((root / 'reports').glob('*.pdf')), (
        'The handover does not claim that the unavailable PDF export created a file'
    )


def request_pdf_and_header(actor):
    actor.connect()
    toggle = native.control_expression('assistant.toggle')
    if not native.qml(actor, f'({toggle})?.assistantSelected ?? false'):
        actor.command('click', name='assistant.toggle')
    actor.until(
        lambda row: native._unique_input_control(row, 'assistant.composer', fully=True) is not None
    )
    composer = native.control_expression('assistant.composer', exposed=True)
    prompt = 'Inspect the project, read the measurement header, and save a PDF report.'
    native.qml(actor, f'({composer}).text = {json.dumps(prompt)}')
    actor.until(lambda row: native._unique_input_control(row, 'assistant.send', fully=True))
    actor.command('click', name='assistant.send')


def test_different_finished_steps_share_one_expandable_row(main_actor, tmp_path):
    actor = main_actor([
        [
            {'message_stream': {'chunk': FIRST_REPLY, 'count': 1}},
            native.tool_call('inspect_project', 'inspect-saved-project'),
            native.tool_call('list_parameters', 'list-saved-parameters'),
        ]
    ])
    root = native.copied_estimate_project(tmp_path, overrides=False)
    assert actor.command('open', path=str(root))['reply']['opened'], (
        'Open a saved project with parameters before observing the finished assistant steps'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    actor.connect()
    actor.request('Inspect this project and list its parameters.')
    actor.until(lambda row: len(actor.responses()) == 2 and row['ui']['state'] == 'idle')
    assert all(row['result']['success'] for row in actor.responses()), (
        'The transcript must contain two different successful steps between the assistant replies'
    )
    rows = step_rows(actor)
    assert rows is not None, 'Both assistant replies must be rendered in the observed transcript'
    assert len(rows) == 1 and re.search(r'\b2\s+steps\b', rows[0]['caption'], re.IGNORECASE), (
        'The two finished steps must share one labelled disclosure row that gives their count'
    )
    step_rows(actor, open_row=0)
    actor.until(lambda _: len(step_rows(actor) or ()) == 3)
    rows = step_rows(actor)
    assert [row['caption'] for row in rows[1:]] == [
        'Inspect the current project',
        'Inspect model parameters',
    ], 'Opening the summary must expose both original expandable steps in their execution order'


def test_group_with_a_failed_step_shows_the_failure_icon(main_actor, tmp_path):
    # A provider tool can finish its call and report a failed result. The
    # attachment refusal below comes from Edi's own native reader instead.
    provider_step = {
        'type': 'dynamicToolCall',
        'id': 'external-pdf-export',
        'namespace': None,
        'tool': 'export_report_pdf',
        'arguments': {},
        'status': 'inProgress',
        'success': None,
        'contentItems': None,
        'durationMs': None,
    }
    completed_step = {
        **provider_step,
        'status': 'completed',
        'success': False,
        'contentItems': [{'type': 'inputText', 'text': 'PDF export is unavailable.'}],
        'durationMs': 1,
    }
    attachment = tmp_path / 'measurement.cif'
    header = '# Detector bank B\ndata_observed\n'
    attachment.write_text(
        header + '_diffrn_radiation_wavelength.wavelength 1.54\n', encoding='utf-8'
    )
    actor = main_actor(
        [
            [
                {'message_stream': {'chunk': FIRST_REPLY, 'count': 1}},
                native.tool_call('inspect_project', 'inspect-saved-project'),
                {
                    'notification': {
                        'method': 'item/started',
                        'params': {'item': provider_step, 'startedAtMs': 1},
                    },
                },
                {
                    'notification': {
                        'method': 'item/completed',
                        'params': {'item': completed_step, 'completedAtMs': 2},
                    },
                },
                native.tool_call(
                    'read_selected_file',
                    'missing-data',
                    file_id='missing-data',
                    offset=0,
                    max_bytes=1024,
                ),
                native.tool_call(
                    'read_selected_file',
                    'read-measurement-header',
                    file_id=attachment.name,
                    offset=0,
                    max_bytes=len(header.encode('utf-8')),
                ),
            ]
        ],
        final_text=PDF_HANDOVER,
    )
    root = native.copied_estimate_project(tmp_path, overrides=False)
    assert actor.command('open', path=str(root))['reply']['opened'], (
        'The assistant starts with the real saved project'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    added = actor.command(
        'selected_add', token=actor.begin_current_file_selection(), paths=[str(attachment)]
    )['reply']
    assert added['added'], 'Use the actual attachment chooser before requesting the header'
    request_pdf_and_header(actor)
    settled = actor.until(lambda row: len(actor.responses()) == 3 and row['ui']['state'] == 'idle')
    responses = actor.responses()
    assert [row['result']['success'] for row in responses] == [True, False, True], (
        'The project inspection and later attachment read succeed around the native refusal'
    )
    assert native.native_result(responses[-1])['selected_text']['text'] == header, (
        'The supported read returns the authored header after the earlier failure and refusal'
    )
    check_pdf_handover(actor, settled, root)
    messages = [row for row in settled['ui']['messages'] if row['kind'] in {'steps', 'activity'}]
    assert [row['kind'] for row in messages] == ['steps', 'activity', 'activity'], (
        f'The display keeps the refusal and the later read outside the completed fold: {messages}'
    )
    summary, refused, recovered = [row['payload'] for row in messages]
    assert summary['count'] == 2, 'The summary counts the successful and explicitly failed calls'
    assert [row['nativeOutcome']['status'] for row in (refused, recovered)] == [
        'refused',
        'completed',
    ], 'The display retains the refused read in its original place before the completed read'

    rows = step_rows(actor, final=PDF_HANDOVER) or ()
    assert len(rows) == 3 and rows[0]['caption'] == '2 steps', (
        f'The panel shows the collapsed summary followed by the two individual reads: {rows}'
    )
    assert rows[0]['icons'] == ['ed:fit-failed-or-was-refused'], (
        f'The completed fold shows exactly the failure icon: {rows[0]}'
    )
    step_rows(actor, open_row=1, final=PDF_HANDOVER)
    details = native.qml(
        actor,
        'testAppObjects.snapshot().find(item=>item.objectName==="assistant.activity.details"'
        '&&item.visible&&item.text.length>0)?.text ?? ""',
    )
    assert re.search(r'no attached file has this file_id', details, re.IGNORECASE), (
        f'Opening the standalone refusal shows why the attachment read was refused: {details!r}'
    )
