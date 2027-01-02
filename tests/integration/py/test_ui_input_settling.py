"""Exercise real input ordering with deterministic delayed viewport transitions."""

import json
import re
import subprocess
from pathlib import Path

from tests.fixtures.node_runtime import NODE_SECONDS

ROOT = Path(__file__).resolve().parents[3]


def test_real_input_waits_for_motion_and_rendering_but_refuses_a_stuck_viewport():
    source = (ROOT / 'tests/unit/app/UiInteraction.js').read_text()
    for line in ('.pragma library', '.import edi.app as App'):
        assert source.count(line) == 1, f'The shared press helpers declare {line} once'
        source = source.replace(line, '')
    driver = r"""
const lines = [];
console.info = line => lines.push(line);
const App = {InputPause: {active: false}, AppState: {}};
function scenario(kind) {
    const slides = kind === "slide" || kind === "endless" || kind === "late";
    App.InputPause.active = slides;
    App.AppState = {moving: slides, sideMoving: slides, sheetMoving: false};
    let waits = 0;
    lines.length = 0;
    let frames = 0, presses = 0, updates = 0, message = "", renderedBeforePress = false;
    const root = {visible:true,width:400,height:300,children:[],moving:true};
    const tab = {objectName:"sideBar.tab.extras",visible:true,enabled:true,
                 width:50,height:25,checked:false,parent:root,children:[]};
    root.children = [tab];
    const window = {contentItem:root,contentArea:[root],appBarCentralTabs:{currentIndex:0},
                    update() { ++updates; }};
    function tick() { ++frames; if (kind !== "stuck" && frames >= 2) root.moving = false; }
    function require(ok, why) { if (!ok) throw Error(why); }
    const test = {
        verify:require,
        // The press is taken up to 0.4 s into the slide, the sidebar stands a little later.
        wait() {
            ++waits;
            if ((kind === "slide" || kind === "late") && waits === 2)
                App.InputPause.active = App.AppState.moving = false;
            if (kind === "slide" && waits === 4) App.AppState.sideMoving = false;
            if (kind === "replaced" && waits === 4) {
                App.InputPause.active = App.AppState.moving = false;
                root.children = [{...tab}];
            }
        },
        waitForPolish() { return true; },
        waitForRendering() {
            require(updates > 0, "A rendering barrier must request a frame");
            --updates; tick(); renderedBeforePress = presses === 0;
            // A slide begins while the helper looks for its point; the control is made anew in it.
            if (kind === "replaced" && waits === 0)
                App.InputPause.active = App.AppState.moving = true;
            return true;
        },
        tryVerify(fn, deadline, why) {
            for (let n=0;n<8 && !fn();++n) tick();
            require(fn(),why);
        },
        mouseClick(item) {
            ++presses;
            const still = !root.moving && !App.AppState.sideMoving;
            if (still && renderedBeforePress) item.checked = true;
        },
        tryCompare(item, key, value, deadline, why) {
            for (let n=0;n<8 && item[key]!==value;++n) tick();
            require(item[key]===value,why);
        }
    };
    try { click(test,null,window,"sideBar.tab.extras",false,null,ms => Math.min(ms,20)); }
    catch (error) { message = error.message; }
    return {kind,presses,checked:root.children[0].checked,message,waits,lines:[...lines]};
}
process.stdout.write(JSON.stringify(["delayed","stuck","slide","endless","late","replaced"].map(scenario)));
"""
    outcome = subprocess.run(
        ['node', '-e', source + driver],
        capture_output=True,
        text=True,
        timeout=NODE_SECONDS,
        check=False,
    )
    assert outcome.returncode == 0, (
        'The real input actor must execute in the delayed-motion control'
    )
    delayed, stuck, slide, endless, late, replaced = json.loads(outcome.stdout)
    assert delayed['presses'] == 1 and delayed['checked'] and not delayed['message'], (
        'A tab press must wait for viewport motion and a rendered settled layout before input'
    )
    assert stuck['presses'] == 0 and 'before locating' in stuck['message'], (
        'A stuck viewport must fail before tab input and expose the product stall'
    )
    assert delayed['waits'] == 0 and not delayed['lines'], (
        'A press at rest does not wait for a slide and prints no line'
    )
    assert slide['presses'] == 1 and slide['checked'] and slide['waits'] == 4, (
        'A press that comes within a slide is sent once the sidebar stands'
    )
    assert len(slide['lines']) == 1 and re.fullmatch(
        r'A press waited \d+ ms, moved: moving, sideMoving', slide['lines'][0]
    ), 'A press that waited prints one line with the time and what moved'
    assert replaced['presses'] == 1 and replaced['checked'] and not replaced['message'], (
        'A control that a slide replaced is looked up again, so the press reaches the new one'
    )
    assert endless['presses'] == 0 and re.fullmatch(
        r'Something still moves after \d+ ms \(moving, sideMoving\); '
        r'the app takes no press, and none was sent',
        endless['message'],
    ), 'A slide without end is refused with its own sentence, and nothing is pressed'
    assert late['presses'] == 0 and re.fullmatch(
        r'Something still moves after \d+ ms \(sideMoving\); '
        r'the app takes presses again, and none was sent',
        late['message'],
    ), 'A sidebar that goes on moving after the pause is named as that'
