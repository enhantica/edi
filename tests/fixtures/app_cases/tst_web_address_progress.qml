// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// From web address… shows its work under the address: the file being downloaded with its megabytes and share, or its
// megabytes alone when the server gives no size, then "Reading the file" while an HDF5 file's patterns are counted. The
// address and the copy choice are locked meanwhile; Cancel stops either step and leaves the window ready for the next
// address, and an error unlocks it. A short download shows nothing.
TestCase {
    id: test

    name: "WebAddressProgress"
    when: windowShown
    width: 900
    height: 600

    readonly property url series: Qt.resolvedUrl("../online_links/series.h5")
    readonly property url structure: Qt.resolvedUrl("../online_sources/easydiffraction/structures/lbco.cif")

    TestWebServer {
        id: server
    }
    WebAddressDialog {
        id: dialog
        project: Session.project
    }
    SignalSpy {
        id: seriesSpy
        target: dialog
        signalName: "seriesReady"
    }
    SignalSpy {
        id: counted
        signalName: "filePatternsCounted"
    }

    // What the window showed when the reading began, and whether Cancel is pressed then.
    property bool cancelWhenReading: false
    property var reading: null
    property bool everShown: false
    Connections {
        target: dialog
        function onReadingChanged() {
            if (!dialog.reading)
                return;
            test.reading = {
                "shown": test.bar().visible,
                "text": test.bar().text,
                "locked": test.address().readOnly
            };
            if (test.cancelWhenReading)
                test.cancel().clicked();
        }
        function onShowWorkChanged() {
            if (dialog.showWork)
                test.everShown = true;
        }
    }

    function bar() {
        return findChild(dialog.contentItem, "webAddress.progress");
    }
    function address() {
        return findChild(dialog.contentItem, "webAddress.address");
    }
    function note() {
        return findChild(dialog.contentItem, "webAddress.note");
    }
    function copyBox() {
        return findChild(dialog.contentItem, "webAddress.copy");
    }
    function cancel() {
        return findChild(dialog.footer, "webAddress.cancel");
    }
    function ok() {
        return findChild(dialog.footer, "webAddress.ok");
    }

    function init() {
        verify(Session.createProject("web-progress", ""), Session.lastError);
        verify(Session.project.createExperiment(), Session.project.lastError);
        counted.target = Session.project;
        cancelWhenReading = false;
        reading = null;
        everShown = false;
        server.sendsSize = true;
        seriesSpy.clear();
        counted.clear();
    }
    function cleanup() {
        server.release();
        dialog.close();
        Session.closeProject();
    }
    function start(kind, path) {
        dialog.openFor(kind, kind === "data" ? Session.project.currentExperiment : null);
        address().text = server.url(path);
        ok().clicked();
    }
    // Held halfway, the download is shown once it has lasted a moment, and everything that would change it is locked.
    function heldDownload(kind, path) {
        start(kind, path);
        tryCompare(server, "held", 1, 10000);
        tryVerify(() => dialog.showWork, 5000, "the download is shown");
        verify(bar().visible);
        verify(!note().visible, "the bar takes the hint's place");
        verify(address().readOnly);
        verify(!copyBox().enabled);
        verify(!ok().enabled);
    }

    function test_a_download_names_its_file_and_its_share() {
        verify(server.serveFile("/data/series.h5", series));
        server.hold("/data/series.h5");
        heldDownload("data", "/data/series.h5");
        tryVerify(() => dialog.search.progressShare > 0.3 && dialog.search.progressShare < 0.7, 5000, String(dialog.search.progressShare));
        verify(!bar().indeterminate);
        verify(/^Downloading series\.h5: [\d.,]+ of [\d.,]+ MB$/.test(bar().text), bar().text);
        server.release();
        tryVerify(() => !dialog.visible, 10000, "the window closes once the file is read");
        verify(reading !== null, "the file was read");
        compare(reading.text, "Reading the file");
        verify(reading.shown, "the bar stays from the download to the reading");
        verify(reading.locked);
        compare(seriesSpy.count, 1);
    }

    function test_a_download_without_a_size_shows_its_megabytes() {
        server.sendsSize = false;
        verify(server.serveFile("/data/series.h5", series));
        server.hold("/data/series.h5");
        heldDownload("data", "/data/series.h5");
        tryVerify(() => /^Downloading series\.h5: [\d.,]+ MB$/.test(bar().text), 5000, bar().text);
        compare(dialog.search.progressShare, -1);
        verify(bar().indeterminate, "a running bar without a share");
    }

    function test_cancel_stops_a_download_and_the_window_stays() {
        verify(server.serveFile("/s/lbco.cif", structure));
        server.hold("/s/lbco.cif");
        heldDownload("structure", "/s/lbco.cif");
        verify(bar().text.indexOf("lbco.cif") >= 0, bar().text);
        cancel().clicked();
        verify(dialog.visible, "Cancel stops the download, not the window");
        verify(!dialog.working);
        verify(!dialog.search.busy);
        verify(!address().readOnly);
        verify(ok().enabled);
        tryVerify(() => note().visible && !bar().visible, 5000);
        // The window loads the next address at once.
        server.release();
        ok().clicked();
        tryVerify(() => !dialog.visible, 10000, "the structure loads");
        compare(Session.project.structures.count, 1);
    }

    // Cancel closes the first connection itself, while the second address loads; the first answer never ends.
    function test_cancel_closes_a_slow_download_while_the_next_loads() {
        server.serveText("/slow/first.cif", "data_first\n" + "# made-up filler\n".repeat(4000));
        verify(server.serveFile("/s/lbco.cif", structure));
        server.hold("/slow/first.cif");
        heldDownload("structure", "/slow/first.cif");
        cancel().clicked();
        address().text = server.url("/s/lbco.cif");
        ok().clicked();
        tryCompare(server, "dropped", 1, 5000, "Cancel closes the first download's connection");
        compare(server.held, 0);
        tryVerify(() => !dialog.visible, 10000, "the second address loads");
        compare(Session.project.structures.count, 1);
    }

    // An address that gets no answer at all is left on Cancel at once, not after the request's own time limit.
    function test_cancel_stops_a_lookup_that_gets_no_answer() {
        server.stall("/quiet/");
        start("structure", "/quiet/");
        tryCompare(server, "stalled", 1, 10000);
        verify(dialog.working);
        cancel().clicked();
        tryCompare(server, "dropped", 1, 5000, "Cancel closes the lookup's connection");
        verify(!dialog.working);
        verify(dialog.visible);
        verify(!address().readOnly);
    }

    function test_cancel_stops_the_reading() {
        verify(server.serveFile("/data/series.h5", series));
        cancelWhenReading = true;
        start("data", "/data/series.h5");
        tryCompare(counted, "count", 1, 10000);
        verify(reading !== null);
        verify(dialog.visible, "Cancel stops the reading, not the window");
        verify(!dialog.working);
        verify(!address().readOnly);
        compare(seriesSpy.count, 0, "nothing goes on after Cancel");
    }

    function test_a_folder_says_which_file_of_how_many() {
        server.serveText("/run/a_1.xye", "10 10 1\n11 12 1\n");
        server.serveText("/run/a_2.xye", "10 11 1\n11 13 1\n");
        server.hold("/run/a_2.xye");
        heldDownload("data", "/run/");
        tryVerify(() => bar().text.indexOf("a_2.xye (2 of 2)") >= 0, 5000, bar().text);
    }

    function test_an_error_shows_and_unlocks() {
        start("structure", "/missing/lbco.cif");
        tryVerify(() => !dialog.working, 10000);
        verify(dialog.visible);
        verify(note().visible);
        verify(dialog.error !== "", "the reason stands under the address");
        verify(!address().readOnly);
        verify(!bar().visible);
    }

    function test_a_short_download_shows_nothing() {
        server.serveText("/data/short.xye", "10 10 1\n11 12 1\n");
        start("data", "/data/short.xye");
        tryVerify(() => !dialog.visible, 10000);
        verify(!everShown, "a download shorter than a moment leaves the hint in place");
    }
}
