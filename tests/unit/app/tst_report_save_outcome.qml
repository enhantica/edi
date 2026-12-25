import QtQuick
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import ReportBoundaryAcceptance 1.0

Rectangle {
    width: 200
    height: 200
    Rectangle {
        id: swatch
        width: 8
        height: 8
        color: "red"
    }
    TestCase {
        name: "ReportSaveOutcome"
        when: windowShown
        property var picture: null
        SignalSpy {
            id: failed
            signalName: "saveFailed"
        }
        SignalSpy {
            id: saved
            signalName: "saved"
        }
        function cleanup() {
            failed.target = null;
            saved.target = null;
            Session.closeProject();
        }
        // The fixture project is named "relations", so its reports are relations.html and relations.pdf.
        function open(pdf, metadata) {
            const location = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/correlations/polynomial-3"));
            verify(SettingsProof.write(location, "reports/report.edi", "_edi.schema_version 3\n_report.html true\n_report.pdf " + pdf + "\n_report.html_offline false\n"), "The copy states which formats are written");
            if (metadata)
                verify(SettingsProof.write(location, "project.edi", "_edi.schema_version 3\n_metadata.name relations\n" + metadata), "The copy states its own dates");
            verify(Session.openProject(location), "The copy opens: " + Session.lastError);
            tryCompare(Session.project, "calculating", false, 15000, "The first calculation finishes");
            failed.target = Session.project.report;
            failed.clear();
            saved.target = Session.project.report;
            saved.clear();
            return location;
        }
        function takePicture() {
            picture = null;
            verify(swatch.grabToImage(result => {
                picture = result.image;
            }), "The picture is requested");
            tryVerify(() => picture !== null, 5000, "The picture is taken");
        }
        function test_row_states_the_format_and_both_times() {
            const location = open(false, "_metadata.created \"01 Feb 2026 03:04:05\"\n_metadata.last_modified \"05 Mar 2026 06:07:08\"\n");
            const before = Math.floor(Date.now() / 1000) * 1000;
            Session.project.report.saveReport("PT Sans");
            const after = Date.now();
            compare(failed.count, 0, "The save succeeds");
            compare(saved.count, 1, "The save is announced once");
            const line = SettingsProof.text(location, "reports/report.edi").split("\n").find(text => text.includes("relations.html"));
            verify(line !== undefined, "The written file has a row");
            const cells = line.replace(/["']/g, " ").trim().split(/\s+/);
            verify(cells.includes("html"), "The row names the format: " + line);
            // 5 March 2026, 06:07:08, written as ISO 8601 in UTC.
            const modified = "2026-03-05T06:07:08Z";
            verify(cells.includes(modified), "The row gives the project's own date: " + line);
            const times = cells.filter(cell => /^\d{4}-\d\d-\d\dT\d\d:\d\d:\d\dZ$/.test(cell) && cell !== modified);
            compare(times.length, 1, "The row gives the time of the save: " + line);
            verify(Date.parse(times[0]) >= before && Date.parse(times[0]) <= after, "The time of the save is now: " + times[0]);
        }
        function test_unwritable_file_stops_the_later_formats_data() {
            return [
                {
                    tag: "html",
                    rows: ""
                },
                {
                    tag: "pdf",
                    rows: "relations.html"
                }
            ];
        }
        function test_unwritable_file_stops_the_later_formats(data) {
            const location = open(true, "");
            const report = Session.project.report;
            // A folder that holds a file stands where the report belongs, so no file can take its place.
            verify(SettingsProof.write(location, "reports/relations." + data.tag + "/kept", "kept"), "The place of the report is taken");
            report.saveReport("PT Sans");
            compare(failed.count, 1, "The failure is announced once");
            const message = String(failed.signalArguments[0][0]);
            verify(message.includes("could not be written") && message.includes("relations." + data.tag), "The message names the file: " + message);
            compare(saved.count, 0, "A failed save is not announced as saved");
            compare(report.savedReports.map(row => row.name).join(","), data.rows, "Only the files written before the failure have rows");
            compare(SettingsProof.text(location, "reports/relations." + data.tag + "/kept"), "kept", "What stood there is left alone");
            if (data.tag === "html")
                compare(SettingsProof.fileFacts(location, "reports/relations.pdf").exists, false, "The format after the failure is not written");
        }
        function test_figure_names_belong_to_one_save() {
            open(false, "");
            const report = Session.project.report;
            takePicture();
            report.prepareSave();
            report.setFigure("structure-0", picture);
            report.setFigure("pattern-1", picture);
            report.saveReport("PT Sans");
            compare(failed.count, 0, "The save with figures succeeds");
            compare(report.lastSavedFigures.join(","), "pattern-1,structure-0", "The names of the figures are given in alphabetical order");
            report.saveReport("PT Sans");
            compare(failed.count, 0, "The save without figures succeeds");
            compare(report.lastSavedFigures.length, 0, "The next save has no figures of the one before");
        }
        function test_figures_of_an_older_report_are_refused() {
            const location = open(false, "");
            const report = Session.project.report;
            report.active = true;
            takePicture();
            report.prepareSave();
            report.setFigure("structure-0", picture);
            Session.project.title = "Changed after the figures";
            tryVerify(() => BoundaryProof.fullModel(report).title === "Changed after the figures", 5000, "The report follows the new title");
            report.saveReport("PT Sans");
            compare(failed.count, 1, "The save is refused");
            verify(/changed while its figures were taken/.test(String(failed.signalArguments[0][0])), "The message gives the reason: " + failed.signalArguments[0][0]);
            compare(saved.count, 0, "A refused save is not announced as saved");
            compare(SettingsProof.fileFacts(location, "reports/relations.html").exists, false, "A refused save writes no file");
            compare(report.savedReports.length, 0, "A refused save has no row");
            report.saveReport("PT Sans");
            compare(failed.count, 1, "The refused figures are not kept for the next save");
            compare(saved.count, 1, "The next save succeeds");
        }
    }
}
