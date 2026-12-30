// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "UiInteraction.js" as Ui

TestCase {
    when: windowShown
    property var app
    readonly property string sidebarButton: "appBar.button.sideBar"
    readonly property string assistantButton: "assistant.toggle"
    property string pageName: "structure"

    Component {
        id: application
        Main { visible: true }
    }

    function start(width = 800, height = 800, page = "structure") {
        pageName = page;
        const fixture = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/e04_t1/editable-project"));
        verify(Session.openProject(fixture), "The narrow-window witness starts with a real editable project");
        app = application.createObject(null, {width, height});
        verify(app, "The narrow-window witness uses the production Main window");
        app.requestActivate();
        tryCompare(app, "active", true, 2500, "The actual window owns input");
        Ui.click(this, Probe, app, "appBar.tab." + pageName);
        // Startup can restore its last geometry after creating Main.
        resize(width, height);
    }

    function cleanup() {
        if (app) {
            app.close();
            app.destroy();
            app = null;
        }
        Session.closeProject();
    }

    function button(name) {
        let control;
        tryVerify(() => {
            control = Ui.find(Ui.windowRoot(app), name);
            return control && Ui.exposed(control);
        }, 2000, "The real right app bar exposes " + name);
        return control;
    }

    function press(name) {
        if (name === assistantButton) {
            const robot = button(name);
            verify(robot.enabled, "The assistant is available from the app bar");
            const point = Ui.clickPoint(robot);
            mouseClick(robot, point.x, point.y);
            return;
        }
        Ui.click(this, Probe, app, name);
    }

    function pane(name) {
        return findChild(Ui.page(app), "workflow." + pageName + "." + name);
    }

    function shown(item) {
        return item && item.opacity > 0.99 && Ui.exposed(item);
    }

    function panes(main, side) {
        tryVerify(() => Boolean(shown(pane("mainContent"))) === main &&
                        Boolean(shown(pane("sidebarHost"))) === side, 2500,
                  "Only the selected panes are exposed in the loaded " + pageName + " page: main=" + main + ", sidebar=" + side);
        if (main !== side) {
            const item = pane(main ? "mainContent" : "sidebarHost");
            tryVerify(() => Math.abs(item.width - Ui.page(app).width) <= 1, 2000,
                      "The single selected pane fills the workflow page width");
        }
    }

    function resize(width, height = app.height) {
        app.width = width;
        app.height = height;
        tryCompare(app, "width", width, 2000, "The native window reaches the requested logical width");
        tryCompare(app, "height", height, 2000, "The native window reaches the requested logical height");
        Ui.waitForWorkflowPage(this, app);
    }

    function buttons(selected) {
        const side = button(sidebarButton), assistant = button(assistantButton);
        const left = side.mapToItem(app.contentItem, side.width, side.height / 2);
        const right = assistant.mapToItem(app.contentItem, 0, assistant.height / 2);
        verify(left.x <= right.x && Math.abs(left.y - right.y) <= 1,
               "The sidebar button sits immediately to the left of the robot on the same row");
        compare(side.fontIcon, "ed:sidebar-right", "The sidebar keeps its approved icon");
        compare(assistant.fontIcon, "ed:assistant", "The assistant always keeps the robot");
        const blue = control => {
            const ink = control.contentItem.color;
            return ink.b > ink.r + 0.12 && ink.b > ink.g + 0.035;
        };
        tryVerify(() => blue(side) === (selected === "sidebar") && blue(assistant) === (selected === "assistant"),
                  2000, "Only the icon for the pane displayed on the right is painted blue");
    }
}
