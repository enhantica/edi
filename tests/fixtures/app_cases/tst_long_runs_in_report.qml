// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app

// The report page lays out a project's title and description at once, also with a very long run without spaces: the
// search for a place to break it took seconds, and again at each change of the width.
TestCase {
    id: test

    name: "LongRunsInReport"
    when: windowShown
    width: 800
    height: 600

    readonly property int limit: 4000

    Component {
        id: page

        ReportPreview {
            width: 700
            height: 500
        }
    }

    function head(field, text) {
        return Object.assign({
            sections: ["summary"],
            name: "named",
            title: "A title",
            description: "A few words"
        }, {
            [field]: text
        });
    }
    function test_a_long_run_is_laid_out_at_once_data() {
        // A hyphen is held to what follows it there, so it is no place to break either.
        const rows = [];
        for (const field of ["title", "description"])
            for (const [part, tag] of [["x", "one run"], ["x-", "hyphens"]])
                rows.push({
                    tag: `${field}, ${tag}`,
                    field: field,
                    run: "Some words " + part.repeat(512 * 1024 / part.length)
                });
        return rows;
    }
    function test_a_long_run_is_laid_out_at_once(data) {
        const preview = createTemporaryObject(page, test, {
            model: head(data.field, "A few words")
        });
        const label = findChild(preview, "report.preview." + data.field);
        verify(label);
        const words = label.wrapMode;
        let start = Date.now();
        preview.model = head(data.field, data.run);
        waitForRendering(preview, 60000);
        const set = Date.now() - start;
        compare(label.text.replace(/\u2060/g, "").replace(/\u00a0/g, " "), data.run);
        verify(label.lineCount > 100);
        start = Date.now();
        preview.width = 600;
        waitForRendering(preview, 60000);
        const resized = Date.now() - start;
        // With the run gone the words are whole again.
        start = Date.now();
        preview.model = head(data.field, "A few words");
        waitForRendering(preview, 60000);
        const gone = Date.now() - start;
        verify(Math.max(set, resized, gone) < limit, `set ${set} ms, resized ${resized} ms, gone ${gone} ms`);
        compare(label.wrapMode, words);
        compare(words, Text.Wrap);
    }
}
