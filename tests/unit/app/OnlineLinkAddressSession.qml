// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import EdiOnlineHttpFixture 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "MeasuredLoad.js" as MeasuredLoad

OnlineLoadSession {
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
        const server = SettingsProof.fileObservation(mailbox, "custom-address.json");
        verify(server.exists, "The selected payload is served to the worker over loopback HTTP");
        const origin = JSON.parse(server.text).base;
        if (data.structure)
            resetProject(false);
        else
            prepare({kind: "Experiment"});
        const search = Session.onlineSearch;
        verify(OnlineHttpFixture.attach(search), "The web route uses an isolated scripted transport");
        OnlineHttpFixture.clear();
        const selector = openOnline({
            page: data.structure ? AppState.Page.Structure : AppState.Page.Experiment,
            group: data.structure ? "structures" : "experiments",
            action: data.structure ? "web" : "experimentWeb"
        });
        const sources = Array.from({length: selector.count}, (_, index) => selector.textAt(index));
        const source = sources.indexOf("Web address");
        verify(source >= 0, "From web includes the custom address source");
        selector.currentIndex = source;
        selector.activated(source);
        settle();
        const fields = Render.descendants(onlineDialog.contentItem).filter(
            item => item.visible && typeof item.selectAll === "function" && item.readOnly === false);
        compare(fields.length, 1, "The custom address source has one editable input");
        const filename = data.structure ? "lbco.cif" : "lbco_hrpt.edi";
        const commit = "7e21c52fdc7c25f68247244351f775b980ea35ba";
        const base = origin + "/d/";
        const raw = "https://raw.githubusercontent.com/o/r/" + commit + "/d/" + filename;
        let address = base + (data.folder ? "" : filename);
        if (data.github) {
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
        } else if (data.folder) {
            const original = SettingsProof.fileObservation(fixture({file: "easydiffraction/"}), "index.json");
            verify(original.exists, "The folder serves the existing offline collection fixture");
            OnlineHttpFixture.enqueue(200, original.text);
        }
        fields[0].forceActiveFocus();
        verify(SettingsProof.type(fields[0], address), "The address is entered into the ordinary input");
        click(onlineControl("search"));
        const model = data.structure ? Session.project.structures : Session.project.experiments;
        tryVerify(() => {
            settle();
            return onlineDialog.opened && !search.busy && search.results.count > 0;
        }, 5000, "The custom address returns a selectable result in the From web table");
        if (data.github) {
            if (data.folder)
                compare(search.results.count, 1, "A GitHub folder exposes only its direct files");
            verify(OnlineHttpFixture.routeGitHubPayload(search, 0, raw, origin),
                   "The selected payload URL names the resolved GitHub commit before routing to loopback");
        }
        loadResult(0);
        tryCompare(model, "count", 1, 5000, "The selected file reaches the existing model parser: " + search.message);
        if (data.structure)
            compare(Session.project.currentStructure.cell.lengthA.value, 3.88,
                    "The loaded CIF keeps its independently recorded lattice parameter");
        else
            compare(Session.project.currentExperiment.instrument.parameterNamed("setup_wavelength").value, 1.494,
                    "The loaded experiment keeps its independently recorded wavelength");
        const requests = Array.from(OnlineHttpFixture.requests());
        if (data.github && data.folder) {
            const listing = requests.find(url => url.startsWith("https://api.github.com/repos/o/r/contents/d?"));
            verify(listing !== undefined, "A GitHub folder uses the contents API");
            compare(OnlineHttpFixture.query(listing).ref, commit, "The folder listing is pinned to the same commit");
            verify(requests.every(url => !url.includes("/nested")), "A folder loads direct members only");
        } else if (data.folder) {
            verify(requests.includes(base + "index.json"), "The supplied direct folder's index is read");
        }
    }

    function measuredAddressSource() {
        resetProject();
        const selector = openOnline({
            page: AppState.Page.Experiment,
            group: "experiments",
            action: "dataWeb"
        });
        const source = Array.from({length: selector.count}, (_, index) => selector.textAt(index))
            .indexOf("Web address");
        verify(source >= 0, "From web offers a direct address for measured patterns");
        selector.currentIndex = source;
        selector.activated(source);
        settle();
        tryVerify(() => onlineControl("field.address").visible, 3000,
                  "The chosen source presents the direct address input");
        return selector;
    }

    function check_address_source_caption() {
        const selector = measuredAddressSource();
        compare(onlineDialog.search.sourceId, "web", "The chosen source key is the Web address");
        tryCompare(selector, "displayText", "Web address", 3000,
                   "The closed source selector names its chosen Web address entry");
    }

    function check_measured_address_data() {
        return ["nxs", "h5"].map(extension => ({tag: extension, extension}));
    }

    function check_measured_address(data) {
        const record = SettingsProof.fileObservation(mailbox, "measured-address.json");
        verify(record.exists, "The measured address uses the live loopback HTTP fixture");
        const fixture = JSON.parse(record.text);
        measuredAddressSource();
        const search = onlineDialog.search;
        const project = Session.project;
        const filename = "measured." + data.extension;
        const address = onlineControl("field.address");
        address.forceActiveFocus();
        verify(SettingsProof.type(address, fixture.base + "/" + filename),
               "The local NeXus URL is entered into the ordinary address control");
        click(onlineControl("search"));
        tryVerify(() => {
            settle();
            return !search.busy && (search.results.count > 0 || search.message !== "");
        }, 5000, "The direct address returns a result or its actual refusal");
        compare(search.results.count, 1, "The measured-data page admits the NeXus address: " + search.message);
        MeasuredLoad.run(this, app, project, () => loadResult(0),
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
