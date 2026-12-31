// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import edi.app
import ReportAcceptance 1.0

// Save image when no image comes or no file can be written: the toolbar is back and the user is told.
Item {
    id: surface
    width: 400
    height: 300
    Rectangle {
        id: chart
        property bool transparentImage: false
        width: 300
        height: 200
        color: "white"
        Rectangle {
            id: toolbar
            width: 300
            height: 20
            opacity: 0.8
            color: "gray"
        }
    }
    // A target whose grab the window refuses, as it does for one that is not drawn.
    QtObject {
        id: refusing
        property bool transparentImage: false
        property real width: 300
        property real height: 200
        function grabToImage(answer, size) {
            return false;
        }
    }
    SaveImageButton {
        id: save
        objectName: "failing"
        y: 220
        toolbar: toolbar
    }
    TestCase {
        name: "SaveImageFailure"
        when: windowShown
        SignalSpy {
            id: told
            target: Session
            signalName: "refused"
        }
        function init() {
            told.clear();
            compare(toolbar.opacity, 0.8, "The toolbar is shown before the image is taken");
        }
        function restored(target) {
            compare(toolbar.opacity, 0.8, "The toolbar is shown again");
            compare(target.transparentImage, false, "The background is drawn again");
        }
        // The file the user chooses in the dialog that Save image opens.
        function choose(file) {
            save.target = chart;
            mouseClick(findChild(save, "failing.button"));
            let dialogs = [];
            tryVerify(() => {
                dialogs = SettingsProof.projectFileDialogs(save, false);
                return dialogs.length === 1;
            }, 5000, "Save image asks where to save");
            verify(SettingsProof.chooseProjectLocation(dialogs[0], file, false), "The user chooses the file");
        }
        function test_a_file_that_cannot_be_written_is_told() {
            const directory = SettingsProof.emptyDirectory();
            choose(SettingsProof.childUrl(directory, "missing/image.png"));
            tryCompare(told, "count", 1, 2000, "The user is told that no image was saved");
            verify(/image/i.test(String(told.signalArguments[0][0])), "The message speaks of the image: " + told.signalArguments[0][0]);
            restored(chart);
        }
        function test_an_image_that_does_not_come_is_told() {
            save.target = refusing;
            save.grab();
            tryCompare(toolbar, "opacity", 0.8, 2000, "The toolbar is shown again");
            restored(refusing);
            compare(told.count, 1, "The user is told that no image was saved");
        }
        function test_a_written_file_brings_no_message() {
            const file = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "image.png");
            choose(file);
            tryVerify(() => SettingsProof.savedImageFacts(file).valid, 5000, "The image is written");
            compare(told.count, 0, "No message is shown");
            restored(chart);
        }
    }
}
