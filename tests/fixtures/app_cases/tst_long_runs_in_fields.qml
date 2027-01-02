// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// A field of several lines takes a pasted run without spaces at once, as the chat's message field does: the search for a
// place to break it took seconds, and again at each key.
TestCase {
    id: test

    name: "LongRunsInFields"
    when: windowShown
    width: 800
    height: 600

    readonly property int limit: 5000
    readonly property string run: "Some words " + "x".repeat(512 * 1024)

    TextEdit {
        id: clipboard
    }
    Component {
        id: several

        MultiLineField {
            readonly property Item area: test.findChild(this, "the.area")
            areaObjectName: "the.area"
            width: 400
        }
    }
    Component {
        id: description

        DescriptionTab {
            readonly property Item area: test.findChild(this, "project.description")
            width: 700
            height: 500
        }
    }

    function initTestCase() {
        verify(Session.startUntitledProject(), Session.lastError);
    }
    function cleanupTestCase() {
        Session.closeProject();
    }

    // The preview of a message is a MultiLineField too, which is shown with its text and not typed into.
    function test_a_long_run_is_laid_out_at_once_data() {
        return [
            {
                tag: "several lines",
                field: several
            },
            {
                tag: "project description",
                field: description
            }
        ];
    }
    function test_a_long_run_is_laid_out_at_once(data) {
        const field = createTemporaryObject(data.field, test);
        const area = field.area;
        verify(area);
        const words = area.wrapMode;
        clipboard.text = run;
        clipboard.selectAll();
        clipboard.copy();
        area.forceActiveFocus();
        tryVerify(() => area.activeFocus);
        let start = Date.now();
        area.paste();
        const paste = Date.now() - start;
        compare(area.text, run);
        start = Date.now();
        keyClick("y");
        const key = Date.now() - start;
        compare(area.text, run + "y");
        verify(paste < limit && key < limit, `paste ${paste} ms, key ${key} ms`);
        // With the run gone the words are whole again.
        area.text = "A few words";
        compare(area.wrapMode, words);
    }
    function test_a_field_made_with_a_long_run() {
        const part = run.slice(0, 128 * 1024);
        const start = Date.now();
        const field = createTemporaryObject(several, test, {
            text: part
        });
        waitForRendering(field);
        const took = Date.now() - start;
        compare(field.text, part);
        verify(took < limit, `${took} ms`);
    }
}
