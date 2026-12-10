// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import ReportAcceptance 1.0
import "MeasuredLoad.js" as MeasuredLoad

WebAddressSession {
    function check_address_data() {
        return [
            {tag: "direct-structure", folder: false, github: false, structure: true},
            {tag: "direct-folder", folder: true, github: false, structure: true},
            {tag: "github-file", folder: false, github: true, structure: true},
            {tag: "github-folder", folder: true, github: true, structure: true},
            {tag: "direct-experiment", folder: false, github: false, structure: false}
        ];
    }

    function check_address(data) {
        if (data.structure)
            resetProject(false);
        else
            prepare({kind: "Experiment"});
        const dialog = openAddress(data.structure ? "structure" : "experiment");
        const filename = data.structure ? "lbco.cif" : "lbco_hrpt.edi";
        const commit = "7e21c52fdc7c25f68247244351f775b980ea35ba";
        const base = origin() + "/d/";
        const raw = "https://raw.githubusercontent.com/o/r/" + commit + "/d/" + filename;
        let address = base + (data.folder ? "" : filename);
        if (data.github) {
            const certificate = SettingsProof.fileObservation(mailbox, "github-loopback-certificate");
            verify(certificate.exists && OnlineHttpFixture.trustGithubLoopback(certificate.text.trim()),
                   "The native download trusts the synthetic TLS endpoint in this test process");
            verify(OnlineHttpFixture.attach(Session.onlineSearch), "GitHub uses the isolated scripted transport");
            OnlineHttpFixture.clear();
            address = data.folder ? "https://github.com/o/r/tree/v1/d"
                                  : "https://github.com/o/r/blob/main/d/" + filename;
            OnlineHttpFixture.enqueue(200, JSON.stringify({
                sha: commit, object: {sha: commit, type: "commit"}
            }));
            if (data.folder) {
                OnlineHttpFixture.enqueue(200, JSON.stringify([
                    {type: "file", name: filename, path: "d/" + filename, download_url: raw},
                    {type: "dir", name: "nested", path: "d/nested", download_url: null}
                ]));
            }
        }
        submitAddress(dialog, address);
        const model = data.structure ? Session.project.structures : Session.project.experiments;
        tryCompare(model, "count", 1, 5000, "The address delivers the file directly to the existing model parser");
        if (data.structure)
            compare(Session.project.currentStructure.cell.lengthA.value, 3.88,
                    "The loaded CIF keeps its independently recorded lattice parameter");
        else
            compare(Session.project.currentExperiment.instrument.parameterNamed("setup_wavelength").value, 1.494,
                    "The loaded experiment keeps its independently recorded wavelength");
        if (data.github) {
            const requests = Array.from(OnlineHttpFixture.requests());
            const ref = data.folder ? "v1" : "main";
            compare(requests[0], "https://api.github.com/repos/o/r/commits/" + ref,
                    "The production address resolves the moving GitHub reference first");
            if (data.folder) {
                const listing = requests.find(url => url.startsWith("https://api.github.com/repos/o/r/contents/d?"));
                verify(listing !== undefined, "A GitHub folder uses the contents API");
                compare(OnlineHttpFixture.query(listing).ref, commit, "The folder listing is pinned to the same commit");
                verify(requests.every(url => !url.includes("/nested")), "A folder loads direct members only");
            }
        }
    }

    function check_address_source_caption() {
        resetProject();
        const dialog = openAddress("data");
        compare(dialog.title, "Load measured data from web address",
                "The typed-address route names its source in the dedicated window title");
        dialog.reject();
        tryCompare(dialog, "opened", false, 3000, "Closing the address window returns to its Load menu");
        check_database({tag: "data"});
    }

    function check_measured_address_data() {
        return ["nxs", "h5"].map(extension => ({tag: extension, extension}));
    }

    function check_measured_address(data) {
        const record = SettingsProof.fileObservation(mailbox, "measured-address.json");
        verify(record.exists, "The measured address uses the live loopback HTTP fixture");
        const fixture = JSON.parse(record.text);
        prepareMeasured();
        const dialog = openAddress("data");
        const project = Session.project;
        const filename = "measured." + data.extension;
        MeasuredLoad.run(this, app, project,
                         () => submitAddress(dialog, fixture.base + "/" + filename),
                         {uncheck: ["excludedRegions", "background", "scale"]});
        compare(project.currentExperiment.dataFile, filename, "The experiment names the served file");
        const expected = fixture.axis.map((x, i) => [x, fixture.counts[i]]).sort((a, b) => a[0] - b[0]);
        tryVerify(() => {
            settle();
            return Probe.rows(project.currentExperiment.pattern).length === expected.length;
        }, 5000, "The measured pattern exposes every authored point from the served NeXus file");
        const observed = Probe.rows(project.currentExperiment.pattern)
            .map(row => [row.x, row.intensityMeas]).sort((a, b) => a[0] - b[0]);
        observed.forEach((point, index) => {
            fuzzyCompare(point[0], expected[index][0], 1e-8, "The imported NeXus axis keeps the source value in degrees");
            compare(point[1], expected[index][1], "The imported NeXus intensity keeps the source count");
        });
    }
}
