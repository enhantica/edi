// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import RecoveryCopiesLeft 1.0

// Each recovery folder is written by hand. The names in it: "<id>.lock" is the lock of a copy, "<id>/project" the copy,
// "<id>/.part-<n>" a write that did not end, "<id>/.earlier" the copy a write set aside, "<id>.closed" the mark of a
// deleted copy and "<id>.gone" a folder whose deletion did not end.
TestCase {
    name: "RecoveryCopiesLeft"

    RecoveryFolderLeft {
        id: folder
    }

    function test_start_data() {
        return [
            {
                tag: "nothing written",
                files: ["a.lock"],
                offered: "",
                left: ""
            },
            {
                tag: "only unfinished writes",
                files: ["a.lock", "a/.part-1/project.edi", "a/.part-2/project.edi"],
                offered: "",
                left: ""
            },
            {
                tag: "no copy but another file",
                files: ["a.lock", "a/.part-1/project.edi", "a/notes.txt"],
                offered: "",
                left: "a|a.lock|a/.part-1|a/.part-1/project.edi|a/notes.txt"
            },
            {
                tag: "a copy beside unfinished writes",
                files: ["a.lock", "a/project/project.edi", "a/.part-2/project.edi", "a/.part-3/project.edi"],
                offered: "a",
                left: "a|a.lock|a/project|a/project/project.edi"
            },
            {
                tag: "stopped while a copy was replaced",
                files: ["a.lock", "a/.earlier/project.edi", "a/.part-2/project.edi"],
                offered: "a",
                left: "a|a.lock|a/project|a/project/project.edi"
            },
            {
                tag: "marked as deleted",
                files: ["a.lock", "a.closed", "a/project/project.edi"],
                offered: "",
                left: ""
            },
            {
                tag: "marked as deleted with its folder gone",
                files: ["a.lock", "a.closed"],
                offered: "",
                left: ""
            },
            {
                tag: "a deletion that did not end",
                files: ["a.gone/project/project.edi", "b.lock", "b/project/project.edi", "notes.txt"],
                offered: "b",
                left: "b|b.lock|b/project|b/project/project.edi|notes.txt"
            }
        ];
    }
    // The files go on a thread of their own, so what is left is waited for.
    function test_start(data) {
        verify(folder.lay(data.files));
        compare(folder.start().join("|"), data.offered);
        tryVerify(() => folder.left().join("|") === data.left, 30000, "left in the folder: " + data.left);
        compare(folder.left().join("|"), data.left);
    }
}
