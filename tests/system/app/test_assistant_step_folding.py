"""Finished assistant steps between replies occupy a single expandable line."""

import json
import re

from tests.system.py import test_e11_t5_dev_native_integration as native

frozen_actor_probe = native.frozen_actor_probe
main_actor = native.main_actor

FIRST_REPLY = 'I will check the saved project and its parameters.'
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
    'if(action&&steps.length===1)steps[0].item.click();'
    'return steps.map(row=>{'
    'const pending=[row.item.contentItem];'
    'let icons=[];'
    'while(pending.length){'
    'const item=pending.pop();'
    'if(!item)continue;'
    'if(item.objectName==="assistant.steps.icons") icons=item.segments.map(part=>part.icon||"");'
    'pending.push(...item.children);'
    '}'
    'return {caption:row.item.text, y:row.y, icons};'
    '});'
    '})'
)


def step_rows(actor, *, expand=False):
    expression = OBSERVE.replace('FIRST', json.dumps(FIRST_REPLY)).replace(
        'LAST', json.dumps(native.FINAL)
    )
    return native.qml(actor, expression + ('(true)' if expand else '(false)'))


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
    step_rows(actor, expand=True)
    actor.until(lambda _: len(step_rows(actor) or ()) == 3)
    rows = step_rows(actor)
    assert [row['caption'] for row in rows[1:]] == [
        'Inspect the current project',
        'Inspect model parameters',
    ], 'Opening the summary must expose both original expandable steps in their execution order'


def test_group_with_a_failed_step_shows_the_failure_icon(main_actor, tmp_path):
    actor = main_actor([
        [
            {'message_stream': {'chunk': FIRST_REPLY, 'count': 1}},
            native.tool_call('inspect_project', 'inspect-saved-project'),
            native.tool_call('list_parameters', 'list-saved-parameters'),
            native.tool_call(
                'read_selected_file',
                'missing-data',
                file_id='missing-data',
                offset=0,
                max_bytes=1024,
            ),
        ]
    ])
    root = native.copied_estimate_project(tmp_path, overrides=False)
    assert actor.command('open', path=str(root))['reply']['opened'], (
        'The assistant starts with the real saved project'
    )
    actor.until(lambda row: not row['ui']['project']['calculating'])
    actor.connect()
    actor.request('Inspect this project and its parameters, and read the measurement attachment.')
    actor.until(lambda row: len(actor.responses()) == 3 and row['ui']['state'] == 'idle')
    assert [row['result']['success'] for row in actor.responses()] == [True, True, False], (
        'The supported project actions must finish alongside the refused attachment read'
    )
    rows = step_rows(actor) or ()
    groups = [row for row in rows if re.search(r'\b\d+\s+steps\b', row['caption'], re.IGNORECASE)]
    assert len(groups) == 1 and 'ed:fit-failed-or-was-refused' in groups[0]['icons'], (
        'The collapsed summary must display the standard failure icon for failed steps'
    )
    assert 'ed:fit-converged' not in groups[0]['icons'], (
        'The mixed-result summary must not display a success tick'
    )
