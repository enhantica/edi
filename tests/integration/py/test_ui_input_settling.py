"""Exercise real input ordering with deterministic delayed viewport transitions."""

import json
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
const App = {InputPause: {active: false}, AppState: {}};
function scenario(kind) {
    const slides = kind === "slide" || kind === "endless";
    App.InputPause.active = slides;
    App.AppState = {moving: slides, sideMoving: slides, sheetMoving: false};
    let waits = 0;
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
            if (kind === "slide" && waits === 2)
                App.InputPause.active = App.AppState.moving = false;
            if (kind === "slide" && waits === 4) App.AppState.sideMoving = false;
        },
        waitForPolish() { return true; },
        waitForRendering() {
            require(updates > 0, "A rendering barrier must request a frame");
            --updates; tick(); renderedBeforePress = presses === 0; return true;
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
    return {kind,presses,checked:tab.checked,message,waits};
}
process.stdout.write(JSON.stringify(["delayed","stuck","slide","endless"].map(scenario)));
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
    delayed, stuck, slide, endless = json.loads(outcome.stdout)
    assert delayed['presses'] == 1 and delayed['checked'] and not delayed['message'], (
        'A tab press must wait for viewport motion and a rendered settled layout before input'
    )
    assert stuck['presses'] == 0 and 'before locating' in stuck['message'], (
        'A stuck viewport must fail before tab input and expose the product stall'
    )
    assert delayed['waits'] == 0, 'A press at rest does not wait for a slide'
    assert slide['presses'] == 1 and slide['checked'] and slide['waits'] == 4, (
        'A press that comes within a slide is sent once the sidebar stands'
    )
    assert endless['presses'] == 0 and endless['message'] == (
        'The app still slides (moving, sideMoving), so it takes no press; none was sent'
    ), 'A slide without end is refused with its own sentence, and nothing is pressed'
