// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import "../projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest

import edi.app
import edi.app.test

// A description typed while a fit runs waits in its field: the project takes it once the fit has ended, a save writes
// it, closing asks about it, and no other project ever gets it.
Item {
    id: root

    width: 1440
    height: 900

    readonly property string typed: "A long description,\ntyped while the fit runs."

    SignalSpy {
        id: refusals
        target: Session
        signalName: "refused"
    }

    TestCase {
        id: test
        name: "WaitingDescription"
        when: windowShown

        property var window: null
        property string folder: ""

        function copyOf(example) {
            const folder = TestFiles.copyFolder(String(ExampleRoots.fixedUrl(`${example}/project`)).replace("file://", ""));
            verify(folder !== "");
            return folder;
        }
        function open(folder) {
            verify(Session.openProject(TestFiles.url(folder)), Session.lastError);
            tryVerify(() => !Session.project.calculating, 60000);
            tryVerify(() => Session.project.readyForEdit(), 30000);
        }
        function field(name) {
            let found = null;
            tryVerify(() => (found = findChild(test.window, name)) !== null, 20000, name);
            return found;
        }
        function built(item) {
            for (let above = item; above; above = above.parent) {
                if (above instanceof Loader && above.status !== Loader.Ready)
                    return false;
            }
            return true;
        }
        function init() {
            const component = Qt.createComponent("qrc:/qt/qml/edi/app/qml/Main.qml");
            verify(component.status === Component.Ready, component.errorString());
            window = createTemporaryObject(component, null, {
                width: 1440,
                height: 900,
                visible: true
            });
            verify(window);
            refusals.clear();
        }
        // The project of an example with a fit running, and a description typed and left while it runs.
        function typeDuringFit(example, prepare) {
            folder = copyOf(example);
            if (prepare !== undefined)
                prepare();
            open(folder);
            AppState.open(AppState.Page.Project);
            tryVerify(() => Session.project.fit.available, 30000);
            // Typed and left while the fit runs, in one step.
            const summary = field("project.description");
            const title = field("project.title");
            // The page is built in the background: its fields are found before they show the project.
            tryVerify(() => test.built(summary) && summary.text === Session.project.description, 20000);
            Session.project.fit.start();
            verify(Session.project.fit.running);
            summary.forceActiveFocus();
            // As typing does: an assigned text would end the field's binding to the project.
            summary.remove(0, summary.length);
            summary.insert(0, root.typed);
            title.forceActiveFocus();
            verify(Session.project.description !== root.typed);
            compare(summary.text, root.typed);
            compare(refusals.count, 1, "refused once, with its reason");
        }
        function cleanup() {
            const question = findChild(window, "unsavedChanges");
            if (question.visible)
                question.reject();
            if (Session.project !== null) {
                if (Session.project.fit.running)
                    Session.project.fit.cancel();
                tryVerify(() => !Session.project.fit.running, 60000);
            }
            Session.closeProject();
            window = null;
        }

        function test_the_end_of_the_fit_writes_it_and_a_save_keeps_it() {
            typeDuringFit("pd-neut-cwl_lbco-hrpt");
            tryVerify(() => !Session.project.fit.running, 120000);
            tryCompare(Session.project, "description", root.typed, 10000);
            compare(field("project.description").text, root.typed);
            verify(Session.project.modified);
            // A save is refused until the fit's end is settled.
            tryVerify(() => Session.save() || !Session.project.modified, 30000);
            tryVerify(() => !Session.project.modified, 30000);
            verify(TestFiles.readText(folder + "/project.edi").indexOf("typed while the fit runs.") >= 0);
        }

        function test_closing_during_the_fit_asks() {
            typeDuringFit("pd-neut-cwl_lbco-hrpt");
            verify(!Session.project.modified);
            const question = findChild(window, "unsavedChanges");
            let closed = 0;
            AppState.afterChanges(() => ++closed);
            tryVerify(() => question.visible, 5000, "the question counts the waiting text");
            compare(closed, 0);
            compare(refusals.count, 1, "and the refusal is not told again beside it");
        }

        // The assistant's own closing asks once, about the unsaved text, and not first as for a saved project.
        function test_the_assistant_closing_offers_to_save_it() {
            typeDuringFit("pd-neut-cwl_lbco-hrpt");
            const question = findChild(window, "unsavedChanges");
            AppState.afterChanges(() => {}, () => {}, false, "conversation");
            tryVerify(() => question.visible, 5000);
            verify(question.standardButton(Dialog.Save) !== null, "Save is offered");
            verify(question.standardButton(Dialog.Yes) === null, "not Close project");
        }

        // The peak widths have no value at the high angles, so the fit cannot calculate the pattern.
        function test_a_failed_fit_writes_it() {
            typeDuringFit("pd-neut-cwl_lbco-hrpt", () => {
                const path = `${folder}/experiments/hrpt.edi`, text = TestFiles.readText(path);
                const refusing = text.replace("broad_gauss_u 0.08()", "broad_gauss_u 0").replace("broad_gauss_v -0.1()", "broad_gauss_v -1").replace("broad_gauss_w 0.1()", "broad_gauss_w 0.8");
                verify(refusing !== text && TestFiles.writeText(path, refusing));
            });
            tryVerify(() => !Session.project.fit.running, 60000);
            compare(Session.project.fit.outcome, "failed");
            tryCompare(Session.project, "description", root.typed, 10000);
        }

        function test_a_stopped_fit_writes_it() {
            typeDuringFit("pd-neut-cwl_lbco-hrpt");
            Session.project.fit.cancel();
            tryVerify(() => !Session.project.fit.running, 60000);
            tryCompare(Session.project, "description", root.typed, 10000);
            compare(refusals.count, 1);
        }

        // A dataset shown on the chart while the fit goes on may calculate; the text waits on and is not refused again.
        function test_a_series_fit_refuses_it_once() {
            typeDuringFit("pd-neut-tof_ncaf-wish-5bank_scan-6p");
            verify(Session.project.fit.following);
            AppState.open(AppState.Page.Analysis);
            tryVerify(() => !Session.project.fit.running, 120000);
            tryCompare(Session.project, "description", root.typed, 10000);
            compare(refusals.count, 1);
        }

        function test_another_project_never_gets_it() {
            typeDuringFit("pd-neut-cwl_lbco-hrpt");
            const other = copyOf("pd-neut-cwl_nio-d20_synthetic");
            Session.closeProject();
            compare(AppState.waitingDescription, null);
            open(other);
            const own = Session.project.description;
            verify(own !== root.typed);
            compare(field("project.description").text, own);
            AppState.finishDescription();
            wait(300);
            compare(Session.project.description, own);
            verify(!Session.project.modified);
        }
    }
}
