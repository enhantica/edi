.pragma library
.import edi.app as App

function createTestWindow(component, width, height) {
    const window = component.createObject(null, {width, height, visible: true});
    if (window) {
        // Main restores saved geometry during creation, including geometry left by an earlier data row.
        window.showNormal();
        window.width = width;
        window.height = height;
    }
    return window;
}

// The base keeps non-current SwipeView pages alive. Scope lookups to the selected
// page, then test clipping geometry. A decorative z:2 TabBar background does not
// accept input, so stacking order alone is not an exposure oracle.
function page(window) {
    return window.contentArea[window.appBarCentralTabs.currentIndex];
}

// Readiness checks which share a budget must never pass zero to Qt Quick Test:
// several of its wait functions interpret zero as the default five seconds.
function readinessDeadline(testCase, timeout, description) {
    const deadline = Date.now() + timeout;
    return (limit = timeout) => {
        const remaining = deadline - Date.now();
        testCase.verify(remaining > 0, "Readiness deadline expired: " + description);
        return Math.min(remaining, limit);
    };
}

// Qt asks a condition once more after it was met, and judges that second answer. A condition that waits for a frame
// of its own can miss the second frame on a busy machine, so this one keeps its first yes.
function kept(condition) {
    let met = false;
    return () => met || (met = Boolean(condition()));
}

function waitForWorkflowPage(testCase, window, advanceClock = null, timeLeft = ms => ms, limit = 5000) {
    testCase.tryVerify(() => {
        if (advanceClock)
            advanceClock();
        const selected = page(window);
        // The workflow ListView moves its content item even when its moving flag is false.
        const viewport = selected?.parent?.parent;
        return viewport && viewport.currentItem === selected &&
            Math.abs(selected.mapToItem(viewport, 0, 0).x) < 1;
    }, timeLeft(limit), "The selected workflow page is aligned with its viewport before input");
}

// While the sidebar, the chat or a tutorial's card moves, the app takes no press (ADR-0103 W7): a user waits until all
// stand, and so does every press of this file. A case that presses during a move on purpose presses by itself and says
// so in its name.
var waits = 0;  // how often something waited here
function waitUntilStill(testCase, timeLeft = ms => ms, advanceClock = null) {
    if (!App.InputPause.active)
        return;
    const moves = () => ["moving", "sideMoving", "sheetMoving"].filter(name => App.AppState[name]);
    const moved = new Set(moves());
    const begun = Date.now();
    const deadline = begun + timeLeft(2000);
    while (moves().length > 0 && Date.now() < deadline) {
        if (advanceClock)
            advanceClock();
        testCase.wait(5);
        moves().forEach(name => moved.add(name));
    }
    const waited = Date.now() - begun;
    testCase.verify(moves().length === 0, "Something still moves after " + waited + " ms (" + moves().join(", ") + "); the app takes " +
                    (App.InputPause.active ? "no press" : "presses again") + ", and none was sent");
    ++waits;
    console.info("A press waited " + waited + " ms, moved: " + Array.from(moved).join(", "));
}

// A slide can move a control or cover it, so its point is looked for once nothing slides, and again if a slide began
// meanwhile.
function foundAtRest(testCase, look, timeLeft = ms => ms, advanceClock = null) {
    let found;
    do {
        waitUntilStill(testCase, timeLeft, advanceClock);
        found = look();
    } while (App.InputPause.active);
    return found;
}

function windowRoot(window) {
    let root = window.contentItem ?? window;
    while (root.parent) root = root.parent;
    return root;
}

function target(control) {
    if (!control || !control.objectName.startsWith("group.")) return control;
    //  note 8: only explicitly untitled, fixed-open groups use content
    // as their exposure target. A missing/hidden ordinary header still fails.
    if (control.title === "" && control.collapsible === false && control.collapsed === false)
        return control.contentItem;
    return control.titleArea;
}

function clickPoint(control) {
    if (!control || !control.visible || control.width <= 0 || control.height <= 0)
        return null;
    let left = 0, top = 0, right = control.width, bottom = control.height;
    for (let parent = control.parent; parent; parent = parent.parent) {
        if (parent.clip) {
            const clip = control.mapFromItem(parent, 0, 0, parent.width, parent.height);
            left = Math.max(left, clip.x);
            top = Math.max(top, clip.y);
            right = Math.min(right, clip.x + clip.width);
            bottom = Math.min(bottom, clip.y + clip.height);
        }
    }
    // A partially clipped row is actionable through its visible portion. Never
    // click through a viewport boundary merely because the delegate exists.
    return right > left && bottom > top ? {x: (left + right) / 2, y: (top + bottom) / 2} : null;
}

function exposed(control) {
    return clickPoint(control) !== null;
}

function scrollIntoView(control) {
    // A table's own positioning does not scroll an enclosing sidebar Flickable.
    // Move viewports only; the row's production action still needs real input.
    for (let parent = control.parent; parent; parent = parent.parent) {
        if (typeof parent.contentY !== "number" || parent.contentHeight <= parent.height)
            continue;
        const rect = control.mapToItem(parent, 0, 0, control.width, control.height);
        // A sidebar column keeps the titles of its closed groups above and below the open one: they lie over its rows.
        const top = typeof parent.coveredAbove === "number" ? parent.coveredAbove : 0;
        const bottom = parent.height - (typeof parent.coveredBelow === "number" ? parent.coveredBelow : 0);
        if (rect.y < top || rect.y + rect.height > bottom) {
            const origin = typeof parent.originY === "number" ? parent.originY : 0;
            parent.contentY = Math.max(origin, Math.min(origin + parent.contentHeight - parent.height,
                parent.contentY + rect.y + rect.height / 2 - (top + bottom) / 2));
        }
    }
}

// Resize the real window after its startup geometry was restored.
function inCompactWindow(testCase, window, testBody, timeLeft = ms => ms) {
    const [width, height] = [window.width, window.height];
    try {
        window.width = 800;
        window.height = 800;
        testCase.tryCompare(window, "width", 800, timeLeft(5000));
        testCase.tryCompare(window, "height", 800, timeLeft(5000));
        window.update();
        testCase.verify(testCase.waitForRendering(window.contentItem, timeLeft(5000)), "The 800 × 800 window draws after resizing");
        testBody();
    } finally {
        window.width = width;
        window.height = height;
    }
}

// A narrow window shows the main view or the sidebar; its app bar button brings the sidebar back (ADR-0103).
function showSidebar(testCase, probe, window) {
    const button = control(probe, window, "appBar.button.sideBar");
    testCase.verify(button && button.enabled, "The app bar offers its sidebar button");
    if (!button.shows)
        click(testCase, probe, window, "appBar.button.sideBar");
    testCase.tryCompare(button, "shows", true, 2000, "The sidebar button opens the sidebar");
    testCase.verify(testCase.waitForPolish(window.contentItem), "The opened sidebar finishes its layout");
}

// Three decimals as a table at rest shows a value without an uncertainty: no zeros at the end (ADR-0017).
function threeDecimals(number) {
    return number.toFixed(3).replace(/\.?0+$/, "");
}

// Wheel over a scrollable viewport, leaving its clipping and overlay rules active.
function compactClickPoint(testCase, item) {
    for (let viewport = item.parent; viewport; viewport = viewport.parent) {
        if (typeof viewport.contentY !== "number" || !viewport.interactive)
            continue;
        for (let step = 0; step < 12; ++step) {
            waitUntilStill(testCase);
            const center = item.mapToItem(viewport, item.width / 2, item.height / 2);
            const top = viewport.coveredAbove || 0;
            const bottom = viewport.height - (viewport.coveredBelow || 0);
            const dx = viewport.contentWidth <= viewport.width ? 0 :
                center.x < 0 ? 120 : center.x >= viewport.width ? -120 : 0;
            const dy = viewport.contentHeight <= viewport.height ? 0 :
                center.y < top ? 120 : center.y >= bottom ? -120 : 0;
            if ((!dx && !dy) || bottom <= top)
                break;
            const point = clickPoint(viewport);
            if (!point)
                break;
            const x = viewport.contentX;
            const y = viewport.contentY;
            testCase.mouseWheel(viewport, point.x, point.y, dx, dy);
            testCase.tryCompare(viewport, "moving", false, 2000, "The compact viewport finishes scrolling");
            if (viewport.contentX === x && viewport.contentY === y)
                break;
        }
    }
    waitUntilStill(testCase);
    const point = clickPoint(item);
    testCase.verify(item.enabled && point, "The 800 × 800 window exposes the scrolled control: " + item.objectName);
    return point;
}

function rendered(item) {
    if (!item || !item.visible || item.width <= 0 || item.height <= 0)
        return false;
    for (let parent = item.parent; parent; parent = parent.parent) {
        if (parent.clip) {
            const first = item.mapToItem(parent, 0, 0);
            const last = item.mapToItem(parent, item.width, item.height);
            if (last.x <= 0 || last.y <= 0 || first.x >= parent.width || first.y >= parent.height)
                return false;
        }
    }
    return true;
}

function find(root, name, forScrolling = false) {
    if (!root || !root.visible)
        return null;
    if (root.objectName === name && (forScrolling ? inPane(target(root)) : rendered(target(root))))
        return root;
    // Repeater/ListView delegates are visual children, not necessarily QObject children.
    const children = root.children || [];
    for (let i = 0; i < children.length; ++i) {
        const found = find(children[i], name, forScrolling);
        if (found !== null) return found;
    }
    return null;
}

function control(probe, window, name) {
    const root = /^(appBar|home|warning|warnings|statusBar)\./.test(name) ? windowRoot(window) : page(window);
    return find(root, name);
}

function moving(root) {
    if (root.visible === false) return false;  // a hidden view moves nothing under the pointer
    if (root.moving === true || root.currentItem && String(root).startsWith("SwipeView") &&
        Math.abs(root.currentItem.mapToItem(root, 0, 0).x - root.leftPadding) > 1) return true;
    const children = root.children || [];
    return children.some(child => moving(child));
}

function inPane(control) {
    // Inventory/discovery permits vertical scrolling, but never another
    // horizontal SwipeView pane. Input still requires full clipping checks.
    if (!control || !control.visible || !(control.width > 0)) return false;
    for (let parent = control.parent; parent; parent = parent.parent) {
        const point = control.mapToItem(parent, control.width / 2, control.height / 2);
        if (parent.clip && (point.x < 0 || point.x >= parent.width)) return false;
    }
    return true;
}

function groupNames(root) {
    if (!root || !root.visible) return [];
    let names = [];
    if (root.objectName.startsWith("group.")) {
        const header = target(root);
        if (!header) return names;
        if (inPane(header)) names.push(root.objectName.slice(6));
    }
    const children = root.children || [];
    children.forEach(child => names = names.concat(groupNames(child)));
    return names;
}

function selectSidebarTab(testCase, page, suffix, sidebar = null, window = null) {
    const name = "sideBar.tab." + suffix;
    const timeLeft = window ? readinessDeadline(testCase, 5000, name + " before input") : ms => ms;
    waitUntilStill(testCase, timeLeft);
    if (window)
        waitForWorkflowPage(testCase, window, null, timeLeft);
    else
        testCase.tryVerify(() => {
            // A page that is still sliding in takes no click: wait until it stands in its viewport.
            const viewport = page?.parent?.parent;
            return viewport?.currentItem !== page || Math.abs(page.mapToItem(viewport, 0, 0).x) < 1;
        }, timeLeft(5000), "The page with " + name + " has arrived before input");
    let tab;
    testCase.tryVerify(() => {
        tab = find(page, name);
        return tab && tab.visible && tab.enabled;
    }, timeLeft(5000), "The real sidebar exposes " + name + " after its page arrives");
    if (!tab.checked) {
        const point = foundAtRest(testCase, () => window ? pointerAfterFrame(testCase, window, tab, null, timeLeft, true) :
            {x: tab.width / 2, y: tab.height / 2}, timeLeft);
        testCase.mouseClick(tab, point.x, point.y);
    }
    testCase.tryCompare(tab, "checked", true, 2000, "Pointer input selects " + name);
    let owner = sidebar;
    for (let item = tab.parent; !owner && item; item = item.parent) {
        if (item.tabs !== undefined && Array.from(item.tabs).includes(tab))
            owner = item;
    }
    testCase.verify(owner, "The selected tab belongs to the workflow sidebar: " + name);
    const index = Array.from(owner.tabs).indexOf(tab);
    testCase.verify(index >= 0, "The clicked tab is one of that sidebar's declared tabs: " + name);
    const pane = owner.items[index];
    testCase.tryVerify(() => !moving(page) &&
        (!window || (pane && Math.abs(pane.mapToItem(owner, 0, 0).x) < 1)),
        2000, "The selected sidebar pane finishes sliding: " + name);
    testCase.verify(pane && pane.opacity === 1, "The selected sidebar pane is drawn: " + name);
    return pane;
}

function text(root) {
    if (!root || !root.visible) return "";
    let result = typeof root.text === "string" && rendered(root) ? root.text : "";
    const children = root.children || [];
    children.forEach(child => result += "\n" + text(child));
    return result;
}

// ADR-0052 pages are built sequentially in the background. Whole-window polish
// is a stationary-layout gate only after the actual workflow tabs stop preparing.
// Keep this scoped to the declared app-bar owner, not every item with such a flag.
function preparingWorkflowTabs(window) {
    const names = ["appBar.tab.project", "appBar.tab.structure", "appBar.tab.experiment",
                   "appBar.tab.analysis", "appBar.tab.report"];
    const preparing = [];
    function visit(item) {
        if (!item) return;
        if (names.includes(item.objectName) && item.preparing === true)
            preparing.push(item);
        for (const child of item.children || [])
            visit(child);
    }
    visit(window.appBarCentralTabs);
    return preparing;
}

// Preserve the Qt ListView's declared press delay for pointer input to a delegate.
function pressDelayFor(item) {
    let delay = 0;
    for (let parent = item.parent; parent; parent = parent.parent) {
        if (typeof parent.pressDelay === "number")
            delay = Math.max(delay, parent.pressDelay + 1);
    }
    return delay;
}

// The control to press and the point on it, once the layout stands.
function settledTarget(testCase, probe, window, name, localLayout, advanceClock, timeLeft) {
    if (preparingWorkflowTabs(window).length > 0)
        testCase.tryVerify(() => preparingWorkflowTabs(window).length === 0, timeLeft(15000),
                           "ADR-0052: declared workflow-page preparation completes before layout/input settling");
    if (localLayout) {
        // C18 callers explicitly request the target's layout while another live view keeps polishing.
        testCase.tryVerify(() => {
            const found = control(probe, window, name);
            const item = found && found.enabled && exposed(target(found)) ? target(found) : null;
            if (!item) return false;
            for (let ancestor = item; ancestor; ancestor = ancestor.parent)
                if (ancestor.moving === true || testCase.isPolishScheduled(ancestor)) return false;
            return true;
        }, timeLeft(5000), "The enabled, exposed input and its containing layouts settle: " + name);
    } else {
        testCase.tryVerify(() => {
            if (advanceClock)
                advanceClock();
            return !moving(window.contentItem);
        }, timeLeft(2000),
                           "I10/I19: viewports finish moving before locating the next real input");
        testCase.verify(testCase.waitForPolish(window, timeLeft(2000)),
                        "I10/I19: layout updates finish before locating real input");
        window.update();
        testCase.verify(testCase.waitForRendering(window.contentItem, timeLeft(5000)),
                        "I10/I19: the settled layout renders before locating real input");
        testCase.tryVerify(() => {
            const found = control(probe, window, name);
            return found !== null && found.enabled && exposed(target(found));
        }, timeLeft(2000), "I10/I19: real input target is enabled and inside the visible viewport: " + name);
    }
    const item = target(control(probe, window, name));
    return {item, point: clickPoint(item)};
}

function click(testCase, probe, window, name, localLayout = false, advanceClock = null, timeLeft = ms => ms) {
    const {item, point} = foundAtRest(testCase, () =>
        settledTarget(testCase, probe, window, name, localLayout, advanceClock, timeLeft), timeLeft, advanceClock);
    timeLeft(2000);
    testCase.mouseClick(item, point.x, point.y, undefined, undefined, pressDelayFor(item));
    if (advanceClock)
        advanceClock();
    window.update();
    testCase.verify(testCase.waitForRendering(window.contentItem, timeLeft(5000)),
                    "I10/I19: real input is followed by a rendered frame");
    if (name.includes(".tab."))
        testCase.tryCompare(item, "checked", true, timeLeft(2000),
                            "I10/I19: real input selects the requested tab: " + name);
    testCase.tryVerify(() => {
        if (advanceClock)
            advanceClock();
        return !moving(window.contentItem);
    }, timeLeft(2000),
                       "I10/I19: the selected viewport finishes moving before the next input");
    // The pages slide in without saying that they move. The limit is the shortest one the callers set for it themselves.
    if (name.startsWith("appBar.tab.") && page(window))
        waitForWorkflowPage(testCase, window, advanceClock, timeLeft, 2000);
}

function expandGroup(testCase, probe, window, name, localLayout = false, timeLeft = ms => ms) {
    let group = null;
    testCase.tryVerify(() => {
        // Discover a vertical scroll target only in the active horizontal pane.
        // Input still uses the fully clipped control() lookup after scrolling.
        group = find(page(window), name, true);
        return group !== null;
    }, timeLeft(2000), "I10/I19: the group exposure target belongs to the active visible pane: " + name);
    testCase.verify(group !== null, "I10/I19: the selected page owns the requested group: " + name);
    scrollIntoView(target(group));
    if (group.collapsed) click(testCase, probe, window, name, localLayout, null, timeLeft);
    testCase.tryVerify(() => !group.collapsed && Math.abs(group.height -
        (group.titleArea.height + group.spacing + group.contentHeight + group.bottomPadding)) < 0.01,
        timeLeft(2000), "I10/I19: group expansion finishes before its content is positioned or used: " + name);
}

function experimentDialog(testCase, window, name) {
    let dialog;
    testCase.tryVerify(() => {
        dialog = itemsWithProperty(windowRoot(window), "owner").map(item => item.owner)
            .find(owner => owner && owner.objectName === name && owner.opened);
        return !!dialog;
    }, 2000, "Pointer input opens the real dialog: " + name);
    return dialog;
}

function openExperimentType(testCase, probe, window, index = 0, advanceClock = null) {
    const name = "experiments.type." + index;
    let cell;
    testCase.tryVerify(() => (cell = find(page(window), name, true)) !== null, 2000,
                       "The selected experiment row exposes its Type cell");
    scrollIntoView(cell);
    click(testCase, probe, window, name, advanceClock !== null, advanceClock);
    if (advanceClock)
        advanceClock();
    return experimentDialog(testCase, window, "experiments.typeDialog");
}

function experimentTypeField(testCase, dialog, axis) {
    const name = dialog.objectName + ".type." + axis;
    let field;
    testCase.tryVerify(() => (field = find(dialog.contentItem, name, true)) !== null, 2000,
                       "The experiment dialog exposes its selector: " + axis);
    return field;
}

// Delegates follow the visual parent graph used by find(), rather than QObject ownership.
function itemsWithProperty(root, property) {
    if (!root) return [];
    let items = root[property] !== undefined ? [root] : [];
    const children = root.children || [];
    children.forEach(child => items = items.concat(itemsWithProperty(child, property)));
    return items;
}

function parameterPopupName(control) {
    return control.objectName + (control.opensPopup === true ? ".menu.popup" : ".popup");
}

function openAtomType(test, root, cell) {
    const point = foundAtRest(test, () => {
        let exposedAt = null;
        scrollIntoView(cell);
        test.tryVerify(() => cell && cell.enabled && (exposedAt = clickPoint(cell)) !== null,
                       3000, "The atom site's Type cell is an exposed click target");
        return exposedAt;
    });
    test.mouseClick(cell, point.x, point.y);
    return experimentDialog(test, root, "atomType.dialog");
}

function openedParameterPopup(test, control, timeLeft = ms => ms) {
    let popup = null;
    test.tryVerify(() => {
        popup = test.findChild(control, parameterPopupName(control));
        return popup !== null && popup.visible;
    }, timeLeft(2000), "Real pointer input shows the selected parameter's popup");
    test.tryCompare(popup, "opened", true, timeLeft(2000), "The selected parameter's popup finishes its opening animation");
    timeLeft(2000);
    return popup;
}

function parameterPopupItem(test, control, popup, part) {
    return test.findChild(popup.contentItem, parameterPopupName(control) + "." + part);
}

function parameterPopup(test, cell, button) {
    waitUntilStill(test);
    scrollIntoView(cell);
    const point = clickPoint(cell);
    test.verify(point !== null, "The parameter number exposes a real pointer target");
    test.mouseClick(cell, point.x, point.y, button ?? Qt.LeftButton, Qt.NoModifier, pressDelayFor(cell));
    return openedParameterPopup(test, cell);
}

function parameterValue(test, cell, popup) {
    const editor = parameterPopupItem(test, cell, popup, "value");
    test.verify(editor !== null && editor.item === cell.item,
                "The popup value field edits the exact parameter owned by the clicked cell");
    return editor;
}

function focusParameter(test, editor) {
    waitUntilStill(test);
    const point = clickPoint(editor);
    test.verify(point !== null, "The actual value field is exposed");
    test.mouseClick(editor, point.x, point.y);
    test.tryCompare(editor, "activeFocus", true, 2000, "Pointer input focuses the full value editor");
}

function checkPopupValueMark(test, control, popup, editor, kind) {
    const row = parameterPopupItem(test, control, popup, "mark");
    test.verify(!row || !rendered(row), "The parameter popup has no separate explanation line for the " + kind + " mark");
    const badge = editor.valueBadge;
    test.compare(badge.kind, kind, "The Value field owns the expected popup mark");
    const mark = test.findChild(editor, badge.objectName + ".glyph");
    test.verify(mark && rendered(mark), "The " + kind + " mark is drawn inside Value even when it has focus");
    const popupRoot = popup.contentItem;
    const frame = editor.mapToItem(popupRoot, 0, 0, editor.width, editor.height);
    test.verify(frame.x >= -1 && frame.x + frame.width <= popupRoot.width + 1,
                "The full Value field fits the popup at this viewport width");
    const box = mark.mapToItem(editor, 0, 0, mark.width, mark.height);
    test.verify(box.x >= 0 && box.y >= 0 && box.x + box.width <= editor.width + 1 &&
                box.y + box.height <= editor.height + 1,
                "The entire status mark fits within the Value field");
    // positionToRectangle reads the last number's on-screen edge, including any scroll
    // of the actual editor after a long input. The cursor must have its own room.
    const end = editor.positionToRectangle(editor.text.length);
    test.verify(end.x + end.width <= box.x + 1,
                "The full number and its final cursor lie before the mark");
    if (editor.activeFocus)
        test.verify(editor.cursorRectangle.x + editor.cursorRectangle.width <= box.x + 1,
                    "The visible editing cursor never overlaps the status mark");
    if (editor.units !== "") {
        const unit = editor.children.find(item => item !== editor && item.text === editor.units && rendered(item));
        test.verify(unit, "The Value field actually renders its unit");
        test.verify(box.x + box.width <= unit.mapToItem(editor, unit.leftPadding, 0).x + 1,
                    "The status mark leaves room for the unit after it");
    }
}

function threeDigitDisplay(number, keepDecimals = false) {
    const [mantissa, exponent] = number.toExponential(2).split("e");
    const power = Number(exponent);
    const decimal = Number(mantissa + "e" + exponent).toFixed(Math.max(0, 2 - power));
    const text = roundedDisplay(decimal, mantissa + "e" + power);
    return keepDecimals ? text : text.replace(/(\.\d*?)0+(?=×|$)/, "$1").replace(/\.(?=×|$)/, "");
}

function roundedDisplay(decimal, exponentForm) {
    const scientific = scientificText(exponentForm);
    const power = Number(exponentForm.split("e")[1]);
    if (power < 0)
        return power < -4 ? scientific : decimal;
    return scientific && scientific.length < decimal.length ? scientific : decimal;
}

function scientificText(exponentForm) {
    const [mantissa, exponent] = exponentForm.split("e");
    if (exponent === undefined)
        return "";
    const superscript = Array.from(String(Number(exponent)), digit => digit === "-" ? "⁻" : "⁰¹²³⁴⁵⁶⁷⁸⁹"[Number(digit)]).join("");
    return mantissa + "×10" + superscript;
}

function numericText(text) {
    const digits = "⁰¹²³⁴⁵⁶⁷⁸⁹";
    const plain = String(text).trim().replace(/−/g, "-").replace(/\(\d+\)/, "");
    return plain === "" ? NaN : Number(plain.replace(/×10(⁻?[⁰¹²³⁴⁵⁶⁷⁸⁹]+)/, (_, exponent) =>
        "e" + [...exponent].map(digit => digit === "⁻" ? "-" : digits.indexOf(digit)).join("")));
}

// Saves the open project and waits until it is written: a save asked for while an edit is still being calculated
// answers false without an error and is written when the calculation ends (ADR-0149).
function saveProject(test, session, message) {
    test.verify(session.save() || session.lastError === "", message + ": " + session.lastError);
    test.tryVerify(() => !session.project.modified, 15000, message + ": it reaches the project folder");
}
// A button of a dialog's footer by its name, whether the dialog made it or Qt did.
function dialogButton(dialog, name) {
    const named = item => {
        if (item.objectName === name) return item;
        for (const child of item.children || []) {
            const found = named(child);
            if (found) return found;
        }
        return null;
    };
    return dialog?.footer ? named(dialog.footer) : null;
}

function agreeToRemoval(test, project, index) {
    // For a window without the status bar, which shows the question: the test hears it and answers it itself.
    const asked = [];
    const hear = (question, name) => asked.push({question: question, name: name});
    project.oneWayAsked.connect(hear);
    const before = project.experiments.count;
    project.removeExperiment(index);
    project.oneWayAsked.disconnect(hear);
    test.compare(asked.map(one => one.name), ["experiments.removeData"],
                 "ADR-0149: removing an experiment with measured data asks once, before anything is removed");
    test.compare(project.experiments.count, before, "ADR-0149: the experiment stays until the question is answered");
    project.answerOneWay(asked[0].question, true);
    test.compare(project.experiments.count, before - 1, "The agreed removal takes exactly one experiment out of the project");
}

function pointerName(item) {
    return item?.objectName || String(item).split("(")[0];
}

function pointerInside(item, point) {
    return item.contains(Qt.point(point.x, point.y));
}

function visiblePointerPoint(window, item, at) {
    const point = item && item.enabled ? (at ?? clickPoint(item)) : null;
    if (!point || !pointerInside(item, point))
        return null;
    for (let ancestor = item; ancestor; ancestor = ancestor.parent) {
        if (!ancestor.visible || ancestor.opacity <= 0 ||
            (ancestor.clip && !pointerInside(ancestor, item.mapToItem(ancestor, point.x, point.y))))
            return null;
    }
    const scene = item.mapToItem(window.contentItem, point.x, point.y);
    return pointerInside(window.contentItem, scene) ? point : null;
}

// A surface in front of the target can take the press or hide the target.
// Text and layer textures may decorate an input surface without covering it.
function pointerReceiver(root, point, target, alpha, paintOnly) {
    alpha *= root.opacity;
    if (!root.visible || alpha <= 0)
        return null;
    const inside = pointerInside(root, point);
    if (!inside && root.clip)
        return null;
    const children = Array.from(root.children).map((child, index) => ({child, index}))
        .sort((a, b) => b.child.z - a.child.z || b.index - a.index)
        .map(entry => entry.child);
    const receives = !paintOnly && root.enabled && ((typeof root.pressed === "boolean" &&
          (root.acceptedButtons === undefined || (root.acceptedButtons & Qt.LeftButton))) ||
        (typeof root.selectAll === "function" && root.cursorRectangle !== undefined) ||
        Array.from(root.data ?? []).some(handler => /^(QQuick)?(Tap|Point|Drag)Handler\(/.test(String(handler))
            && handler.enabled && (handler.acceptedButtons & Qt.LeftButton)));
    const opaque = alpha >= 0.99 && /^QQuickRectangle[(_]/.test(String(root)) && root.color?.a >= 0.99;
    for (const child of children.filter(item => item.z >= 0)) {
        const top = pointerReceiver(child, child.mapFromItem(root, point.x, point.y), target, alpha, paintOnly);
        if (top) return top;
    }
    if (inside && (root === target || opaque || receives))
        return root;
    for (const child of children.filter(item => item.z < 0)) {
        const top = pointerReceiver(child, child.mapFromItem(root, point.x, point.y), target, alpha, paintOnly);
        if (top) return top;
    }
    return null;
}

function pointerCover(window, item, point, paintOnly = false) {
    const root = windowRoot(window);
    const receiver = pointerReceiver(root, item.mapToItem(root, point.x, point.y), item, 1, paintOnly);
    for (let owner = receiver; owner; owner = owner.parent)
        if (owner === item) return "";
    if (!receiver)
        return "no pointer surface";
    const path = [pointerName(receiver)];
    for (let owner = receiver.parent; owner; owner = owner.parent) {
        if (owner.objectName) path.push(owner.objectName);
    }
    return path.join(" in ");
}

function fullPointerTarget(window, item) {
    const fits = viewport => {
        const rect = item.mapToItem(viewport, 0, 0, item.width, item.height);
        return rect.x >= 0 && rect.y >= 0 &&
            rect.x + rect.width <= viewport.width && rect.y + rect.height <= viewport.height;
    };
    if (!fits(window.contentItem))
        return false;
    for (let ancestor = item.parent; ancestor; ancestor = ancestor.parent) {
        if (ancestor.clip && !fits(ancestor))
            return false;
    }
    return true;
}

// A single frame can look stationary in the middle of a slide.
function pointerAfterFrame(testCase, window, item, at = null, timeLeft = ms => ms, whole = false) {
    const position = () => {
        const point = visiblePointerPoint(window, item, at);
        if (!point || (whole && !fullPointerTarget(window, item)))
            return null;
        for (let ancestor = item; ancestor; ancestor = ancestor.parent) {
            if (ancestor.opacity < 0.99 || ancestor.moving === true || ancestor.folding === true || ancestor.underway === true
                || testCase.isPolishScheduled(ancestor))
                return null;
        }
        return {point, scene: item.mapToItem(window.contentItem, point.x, point.y),
                bounds: item.mapToItem(window.contentItem, 0, 0, item.width, item.height)};
    };
    const name = pointerName(item);
    const deadline = Date.now() + timeLeft(2000);
    const distance = (first, last) => Math.max(
        Math.hypot(last.scene.x - first.scene.x, last.scene.y - first.scene.y),
        Math.hypot(last.bounds.x - first.bounds.x, last.bounds.y - first.bounds.y),
        Math.abs(last.bounds.width - first.bounds.width),
        Math.abs(last.bounds.height - first.bounds.height));
    let previous = null;
    let first = null;
    let still = 0;
    let drewFrame = false;
    let lastMovement = "none observed";
    let state = "waiting for a drawn frame";
    while (Date.now() < deadline) {
        window.update();
        const remaining = deadline - Date.now();
        if (remaining <= 0 || !testCase.waitForRendering(window.contentItem, remaining)) {
            state = drewFrame ? "no further frame was drawn before the deadline" : "no frame was drawn before the deadline";
            break;
        }
        drewFrame = true;
        const next = position();
        if (previous && next) {
            // Check the whole run of frames as well as each step. A gradual slide can otherwise pass.
            const movement = Math.max(distance(previous, next), distance(first, next));
            if (movement > 0.5) {
                lastMovement = movement.toFixed(2) + " px";
                first = next;
                still = 0;
            } else {
                ++still;
            }
            state = "only " + still + " consecutive stationary frames";
            if (still >= 2 && Date.now() <= deadline) {
                testCase.compare(pointerCover(window, item, next.point), "", "The click on " + name + " is covered by");
                return next.point;
            }
        } else {
            first = next;
            still = 0;
            state = next ? "first drawn position" : "target clipped, hidden, disabled or unsettled";
        }
        previous = next;
    }
    testCase.fail("The pointer target is drawn at a settled click position: " + name +
        " (" + state + ", last movement: " + lastMovement + ")");
}

function clickDrawn(testCase, window, item, button = Qt.LeftButton, timeLeft = ms => ms) {
    const point = foundAtRest(testCase, () => {
        testCase.tryVerify(() => {
            scrollIntoView(item);
            const shown = visiblePointerPoint(window, item);
            return shown !== null && pointerCover(window, item, shown) === "";
        }, timeLeft(3000), "The sidebar exposes the enabled, uncovered control: " + pointerName(item));
        return pointerAfterFrame(testCase, window, item, null, timeLeft);
    }, timeLeft);
    testCase.mouseClick(item, point.x, point.y, button, Qt.NoModifier, pressDelayFor(item));
}

// Software-rendered CI presses at the first callback seeing the exposed target.
// A threaded callback alone cannot identify the frame's captured item state.
function pressFirstDrawn(testCase, window, target, reveal, name) {
    let frame = 0;
    let first = null;
    let finished = false;
    let problem = "";
    let hiddenBy = "";
    let armed = true;
    const draw = () => {
        ++frame;
        if (first)
            return;
        const item = target();
        const point = visiblePointerPoint(window, item, null);
        if (!point)
            return;
        // An opaque surface leaves no visible target. A transparent input
        // blocker over an already drawn target must fail on this very frame.
        hiddenBy = pointerCover(window, item, point, true);
        if (hiddenBy)
            return;
        first = {frame, scene: item.mapToItem(window.contentItem, point.x, point.y)};
        problem = pointerCover(window, item, point);
        // Leave the render callback before sending input. If another frame
        // arrives first, the row must fail instead of testing a later frame.
        Qt.callLater(() => {
            if (!armed)
                return;
            if (frame !== first.frame) {
                problem = "another frame arrived before the press";
            } else if (App.InputPause.active) {
                problem = "the app slides, so it takes no press";
            } else {
                const current = item.mapFromItem(window.contentItem, first.scene.x, first.scene.y);
                if (visiblePointerPoint(window, item, current)) {
                    problem = problem || pointerCover(window, item, current);
                    testCase.mouseClick(window.contentItem, first.scene.x, first.scene.y,
                        Qt.LeftButton, Qt.NoModifier, 0);
                } else {
                    problem = problem || "the target moved from its drawn point";
                }
            }
            finished = true;
        });
    };
    window.frameSwapped.connect(draw);
    try {
        reveal();
        window.update();
        testCase.tryVerify(() => finished, 2000, "The first enabled frame is drawn for " + name);
    } finally {
        armed = false;
        window.frameSwapped.disconnect(draw);
        if (!finished && hiddenBy)
            console.info("The drawn target " + name + " remained covered by " + hiddenBy);
    }
    testCase.compare(problem, "", "The first drawn click on " + name + " could not reach its target");
}
