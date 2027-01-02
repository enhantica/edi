// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

// What a table draws after a fit that ran while the table was not shown. The cell's text and the model agree even when
// the picture is old, so the window's pixels are read: the cell must not look as before the fit, and drawing it once more
// must change nothing.
TestCase {
    id: test
    name: "TableValuesAfterFit"
    when: windowShown
    property var appWindow: null

    Component {
        id: application
        Main {
            width: 1440
            height: 900
            visible: true
        }
    }

    function init() {
        Session.closeProject();
        AppState.reset();
        appWindow = application.createObject(null);
        verify(appWindow !== null, "The table is drawn in the application's own window");
        console.log("drawn by the software renderer:", GraphicsInfo.api === GraphicsInfo.Software);
    }
    function cleanup() {
        if (Session.project && Session.project.fit.running) {
            Session.project.fit.cancel();
            tryVerify(() => !Session.project.fit.running, 10000, "The fit stops before its window closes");
        }
        Session.closeProject();
        appWindow.close();
        appWindow.destroy();
        appWindow = null;
        Probe.releaseScratchProjects();
    }

    function openProject() {
        const copy = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/excluded_display/cw"));
        const text = SettingsProof.text(copy, "experiments/pattern.edi");
        verify(text.includes("phase 1\n"), "The fixture states its scale as 1");
        verify(SettingsProof.write(copy, "experiments/pattern.edi", text.replace("phase 1\n", "phase 1()\n")), "The scale of the copied project is free");
        verify(Session.openProject(copy), "The project opens: " + Session.lastError);
        tryVerify(() => appWindow.pagesWanted > 0 && appWindow.pagesBuilt === appWindow.pagesWanted, 20000, "Every page is built before the first click");
        tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project), 20000, "The first pattern is calculated before the fit");
    }
    function shown() {
        tryVerify(() => !Ui.moving(appWindow.contentItem), 5000, "The page and the sidebar stop moving");
        verify(waitForPolish(appWindow.contentItem), "The layout is finished before the window is read");
        wait(300);  // animations of colours and opacity
        // One more frame of the state now shown: a value that changes out of sight is lost in a frame drawn meanwhile.
        grabImage(appWindow.contentItem);
    }
    function cell(name) {
        const found = Render.descendants(Ui.page(appWindow)).filter(item => item.objectName === name && item.item);
        compare(found.length, 1, "The page has one value cell of that name");
        return found[0];
    }
    // The value's colour fades to the one its state asks for, in as many frames as the computer draws: a picture taken
    // before the last of them differs from the next one in every pixel of the text.
    function faded(value) {
        tryVerify(() => Qt.colorEqual(value.color, value.inkColor), 5000, "The value's colour reaches the one its state asks for before the window is read");
    }
    // The cell's pixels, from a picture of the whole window: grabImage(item) reads another place for an item this deep.
    function drawn(item) {
        const picture = grabImage(appWindow.contentItem);
        const box = item.mapToItem(appWindow.contentItem, 0, 0, item.width, item.height);
        verify(box.x >= 0 && box.y >= 0 && box.x + box.width <= appWindow.contentItem.width && box.y + box.height <= appWindow.contentItem.height, "The whole cell lies inside the window");
        const left = Math.ceil(box.x), top = Math.ceil(box.y);
        const width = Math.floor(box.x + box.width) - left, height = Math.floor(box.y + box.height) - top;
        const pixels = [];
        for (let y = top; y < top + height; ++y)
            for (let x = left; x < left + width; ++x)
                pixels.push(String(picture.pixel(x, y)));
        verify(new Set(pixels).size > 2, "The cell's value is drawn as text, not left empty");
        return {left, top, width, height, pixels: pixels.join()};
    }
    function edgePixelMatches(first, second, softwareBorder) {
        if (first.width !== second.width || first.height !== second.height)
            return false;
        if (first.pixels === second.pixels)
            return true;
        // Run 52248425978 observed one OpenGL digit-edge pixel vary by up to two 8-bit RGB steps.
        const firstPixels = first.pixels.split(","), secondPixels = second.pixels.split(",");
        let changed = 0;
        for (let index = 0; index < firstPixels.length; ++index) {
            if (firstPixels[index] === secondPixels[index])
                continue;
            if (softwareBorder ? (index + 1) % first.width !== 0 : ++changed > 1)
                return false;
            const limit = softwareBorder ? 1 : 2;
            const old = Qt.color(firstPixels[index]), now = Qt.color(secondPixels[index]);
            if (old.a !== now.a || ["r", "g", "b"].some(channel =>
                    Math.abs(Math.round(old[channel] * 255) - Math.round(now[channel] * 255)) > limit))
                return false;
        }
        return true;
    }
    function reportDrawnCell(tag, stage, frame) {
        // Equal consecutive pixels share a run, so a failed row's output retains the entire cell.
        const runs = [];
        for (const colour of frame.pixels.split(",")) {
            const previous = runs[runs.length - 1];
            if (previous?.[0] === colour)
                ++previous[1];
            else
                runs.push([colour, 1]);
        }
        console.info("TABLE_CELL_FRAME " + JSON.stringify({tag, stage, left: frame.left, top: frame.top,
                     width: frame.width, height: frame.height, runs}));
    }
    function fit() {
        Ui.click(test, Probe, appWindow, "statusBar.fit.button");
        tryVerify(() => !Session.project.fit.running && Session.project.fit.outcome !== "", 30000, "The fit ends");
        verify(Session.project.fit.outcome !== "failed", "The fit succeeds: " + Session.project.fit.status);
        shown();
        Probe.visibleDialogs(appWindow).forEach(dialog => dialog.close());
        tryVerify(() => Probe.visibleDialogs(appWindow).length === 0, 5000, "The fit results window closes");
        shown();
    }

    function test_drawn_value_data() {
        return [
            {
                tag: "fit-on-the-extra-tab",
                away: true
            },
            {
                tag: "table-kept-open",
                away: false
            }
        ];
    }
    function test_drawn_value(data) {
        openProject();
        AppState.analysisRows.parameterAt(2).free = true;
        Ui.click(test, Probe, appWindow, "appBar.tab.analysis");
        Ui.selectSidebarTab(test, Ui.page(appWindow), "basic");
        shown();
        const value = cell("parameters.value.2");
        const before = value.item.value;
        const textBefore = value.text;
        faded(value);
        const drawnBefore = drawn(value);

        if (data.away) {
            Ui.selectSidebarTab(test, Ui.page(appWindow), "extras");
            shown();
        }
        fit();
        if (data.away) {
            Ui.selectSidebarTab(test, Ui.page(appWindow), "basic");
            shown();
        }

        verify(value.item.value !== before && value.text !== textBefore, "The fit changes the value the cell holds");
        faded(value);
        const drawnAfter = drawn(value);
        value.update();
        shown();
        faded(value);
        const redrawn = drawn(value);
        // Run 52594267624 showed one level of software shading at the cell's right border.
        const softwareBorder = !data.away && GraphicsInfo.api === GraphicsInfo.Software;
        const openGlEdge = !data.away && GraphicsInfo.api === GraphicsInfo.OpenGL;
        function matches(first, second) {
            if (softwareBorder || openGlEdge)
                return edgePixelMatches(first, second, softwareBorder);
            return first.pixels === second.pixels;
        }
        const redrawMatches = matches(drawnAfter, redrawn);
        const firstFrameIsStale = matches(drawnBefore, drawnAfter);
        const redrawnFrameIsStale = matches(drawnBefore, redrawn);
        if (!redrawMatches || firstFrameIsStale || redrawnFrameIsStale) {
            reportDrawnCell(data.tag, "before", drawnBefore);
            reportDrawnCell(data.tag, "after", drawnAfter);
            reportDrawnCell(data.tag, "redrawn", redrawn);
        }
        verify(!redrawnFrameIsStale, "The new value looks different from the old one once the cell is drawn again");
        verify(!firstFrameIsStale, `After the fit the table draws ${value.text}, the value it holds, not ${textBefore} from before the fit`);
        verify(redrawMatches, "The table draws the same when the cell is drawn once more, so nothing in it was out of date");
    }
}
