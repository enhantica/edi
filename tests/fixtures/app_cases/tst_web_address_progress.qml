// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest

import edi.app
import edi.app.test

// From web address… shows its work under the address: the file being downloaded with its megabytes and share, or its
// megabytes alone when the server gives no size, then "Reading the file" while an HDF5 file's patterns are counted. The
// address and the copy choice are locked meanwhile; Cancel stops either step and leaves the window ready for the next
// address, and an error unlocks it. Downloaded structures and experiments are read before they are added, shown the same
// way, and Cancel then leaves the project unchanged. A short download shows nothing.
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
    // The downloaded file, removed once it was read when asked.
    property string downloaded: ""
    property bool removeOnRead: false
    property bool removed: false
    Connections {
        target: dialog.search
        function onFileReady(kind, file) {
            test.downloaded = file;
        }
    }
    Connections {
        target: Session.project
        function onDownloadsRead(request) {
            if (test.removeOnRead && test.downloaded !== "")
                test.removed = server.removeLocal(test.downloaded);
        }
    }
    Connections {
        target: dialog
        function onReadingChanged() {
            // One step later, once the window has followed the change: nobody sees or presses it before.
            if (dialog.reading)
                Qt.callLater(test.whileReading);
        }
        function onShowWorkChanged() {
            if (dialog.showWork)
                test.everShown = true;
        }
    }

    function whileReading() {
        if (!dialog.reading)
            return;
        reading = {
            "shown": bar().visible,
            "text": bar().text,
            "locked": address().readOnly
        };
        if (cancelWhenReading)
            cancel().clicked();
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
        downloaded = "";
        removeOnRead = false;
        removed = false;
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
        const dropped = server.dropped;
        cancel().clicked();
        address().text = server.url("/s/lbco.cif");
        ok().clicked();
        tryVerify(() => server.dropped === dropped + 1, 5000, "Cancel closes the first download's connection");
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
        const dropped = server.dropped;
        cancel().clicked();
        tryVerify(() => server.dropped === dropped + 1, 5000, "Cancel closes the lookup's connection");
        verify(!dialog.working);
        verify(dialog.visible);
        verify(!address().readOnly);
    }

    // Cancel while the patterns are counted ends the count: its answer does not come, seen once a later load has ended.
    function test_cancel_stops_the_reading() {
        verify(server.serveFile("/data/series.h5", series));
        cancelWhenReading = true;
        start("data", "/data/series.h5");
        tryVerify(() => reading !== null, 10000);
        verify(dialog.visible, "Cancel stops the reading, not the window");
        verify(!dialog.working);
        verify(!address().readOnly);
        loadAfterCancel();
        compare(counted.count, 0, "the cancelled count does not answer");
        compare(seriesSpy.count, 0, "nothing goes on after Cancel");
    }

    // Made-up files for the reading cases.
    function madeUpStructure(name, a) {
        return "data_" + name + "\n_cell.length_a " + a + "\n_cell.length_b " + a + "\n_cell.length_c " + a + "\n_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\n_space_group.name_H-M_alt 'P m -3 m'\nloop_\n_atom_site.label\n_atom_site.type_symbol\n_atom_site.fract_x\n_atom_site.fract_y\n_atom_site.fract_z\n_atom_site.occupancy\n_atom_site.B_iso_or_equiv\n_atom_site.adp_type\nFe Fe 0 0 0 1 0.4 Biso\nO O 0.5 0.5 0.5 1 0.6 Biso\n";
    }
    function madeUpExperiment(name, structure) {
        return "data_" + name + "\n_edi.schema_version 3\n_experiment_type.sample_form powder\n_experiment_type.beam_mode \"constant wavelength\"\n_experiment_type.radiation_probe neutron\n_experiment_type.scattering_type bragg\n_experiment_type.dimensionality 1d\n_experiment_type.polarisation unpolarised\n_peak.type cwl-tch-pseudo-voigt\n_instrument.setup_wavelength 1.5\nloop_\n_linked_structure.structure_id\n_linked_structure.scale\n" + structure + " 1\nloop_\n_data.two_theta\n_data.intensity_meas\n_data.intensity_meas_su\n10 100 10\n10.1 120 11\n10.2 104 10\n";
    }
    // After a Cancel during the reading, the window loads another structure; the cancelled read has had its chance to
    // answer by then, and the project holds only this one.
    function loadAfterCancel() {
        const before = Session.project.structures.count;
        cancelWhenReading = false;
        server.serveText("/after/later.cif", madeUpStructure("later", 4.2));
        dialog.openFor("structure", null);
        address().text = server.url("/after/later.cif");
        ok().clicked();
        tryVerify(() => !dialog.visible, 10000, "the next structure loads");
        compare(Session.project.structures.count, before + 1);
    }
    // The downloaded files are being read: the window says so and is locked; Cancel then leaves the project as it was.
    function cancelReading(kind, path) {
        const structures = Session.project.structures.count;
        const experiments = Session.project.experiments.rowCount();
        // Forgets the reading of what was loaded before.
        reading = null;
        cancelWhenReading = true;
        start(kind, path);
        tryVerify(() => reading !== null, 10000, "the reading began");
        compare(reading.text, "Reading the file");
        verify(reading.locked);
        verify(dialog.visible, "Cancel stops the reading, not the window");
        verify(!dialog.working);
        loadAfterCancel();
        compare(Session.project.structures.count, structures + 1, "only the later structure was added");
        compare(Session.project.experiments.rowCount(), experiments, "no experiment was added");
    }

    // A refusal is worded from what the reading found: the downloaded file is gone by the time it is said.
    function test_a_refusal_is_worded_without_opening_the_file_again() {
        const experiments = Session.project.experiments.rowCount();
        server.serveText("/x/thing.edi", madeUpStructure("thing", 4.3));
        removeOnRead = true;
        start("experiment", "/x/thing.edi");
        tryVerify(() => dialog.error !== "", 10000, "the experiment is refused");
        verify(removed, "the file was removed before the load");
        verify(dialog.error.indexOf("thing.edi holds a structure.") === 0, dialog.error);
        compare(Session.project.experiments.rowCount(), experiments);
    }

    function test_cancel_while_a_structure_is_read() {
        server.serveText("/m/first.cif", madeUpStructure("first", 4.0));
        cancelReading("structure", "/m/first.cif");
    }

    function test_cancel_while_a_folder_of_structures_is_read() {
        server.serveText("/f/one.cif", madeUpStructure("one", 4.0));
        server.serveText("/f/two.cif", madeUpStructure("two", 5.0));
        cancelReading("structure", "/f/");
    }

    // Experiments that would load: the structure they link is in the project first.
    function test_cancel_while_a_folder_of_experiments_is_read() {
        server.serveText("/held/held.cif", madeUpStructure("held", 4.1));
        dialog.openFor("structure", null);
        address().text = server.url("/held/held.cif");
        ok().clicked();
        tryVerify(() => !dialog.visible, 10000, "the linked structure loads");
        server.serveText("/e/one.edi", madeUpExperiment("one", "held"));
        server.serveText("/e/two.edi", madeUpExperiment("two", "held"));
        cancelReading("experiment", "/e/");
    }

    function test_cancel_while_an_indexed_experiment_and_its_structure_are_read() {
        server.serveText("/c/index.json", JSON.stringify({
            "schema": "edi-data-index/1",
            "entries": [
                {
                    "id": "made",
                    "kind": "structure",
                    "name": "Made-up structure",
                    "files": [
                        {
                            "path": "made.cif",
                            "format": "cif"
                        }
                    ]
                },
                {
                    "id": "made-run",
                    "kind": "experiment",
                    "name": "Made-up run",
                    "structures": ["made"],
                    "files": [
                        {
                            "path": "run.edi",
                            "format": "edi"
                        }
                    ]
                }
            ]
        }));
        server.serveText("/c/made.cif", madeUpStructure("made", 4.5));
        server.serveText("/c/run.edi", madeUpExperiment("run", "made"));
        cancelReading("experiment", "/c/");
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
