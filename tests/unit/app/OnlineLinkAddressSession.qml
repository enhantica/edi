// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiOnlineHttpFixture 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render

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
        resetProject(false);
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
        const relative = (data.structure ? "structures/" : "experiments/") + filename;
        const commit = "7e21c52fdc7c25f68247244351f775b980ea35ba";
        const base = "https://fixture.invalid/d/";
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
        verify(OnlineHttpFixture.enqueueFile(200, fixture({file: "easydiffraction/" + relative})),
               "The served file is the retained structure or experiment input");
        fields[0].forceActiveFocus();
        verify(SettingsProof.type(fields[0], address), "The address is entered into the ordinary input");
        const controls = Render.descendants(onlineDialog.contentItem);
        const load = controls.find(item => item.visible && item.text === "Load" && typeof item.clicked === "function");
        verify(load !== undefined, "The custom address has a load action");
        click(load);
        const model = data.structure ? Session.project.structures : Session.project.experiments;
        tryVerify(() => {
            settle();
            return model.count === 1 || onlineDialog.opened && search.results.count > 0;
        }, 5000, "The custom address reaches the normal loader or its ordinary results table");
        if (model.count === 0)
            loadResult(0);
        tryCompare(model, "count", 1, 5000, "The selected file reaches the existing model parser");
        if (data.structure)
            compare(Session.project.currentStructure.cell.lengthA.value, 3.88,
                    "The loaded CIF keeps its independently recorded lattice parameter");
        else
            compare(Session.project.currentExperiment.instrument.parameterNamed("setup_wavelength").value, 1.494,
                    "The loaded experiment keeps its independently recorded wavelength");
        const requests = Array.from(OnlineHttpFixture.requests());
        if (data.github) {
            verify(requests.includes(raw), "The payload request names the resolved GitHub commit");
            if (data.folder) {
                const listing = requests.find(url => url.startsWith("https://api.github.com/repos/o/r/contents/d?"));
                verify(listing !== undefined, "A GitHub folder uses the contents API");
                compare(OnlineHttpFixture.query(listing).ref, commit, "The folder listing is pinned to the same commit");
                verify(requests.every(url => !url.includes("/nested")), "A folder loads direct members only");
            }
        } else {
            verify(requests.some(url => url.startsWith(base)), "The supplied direct location is read");
        }
    }
}
