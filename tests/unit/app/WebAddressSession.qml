// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import OnboardingAcceptance 1.0
import "RenderedTable.js" as Render
import "MeasuredLoad.js" as MeasuredLoad

OnlineLoadSession {
    function route(kind) {
        if (kind === "structure")
            return {page: AppState.Page.Structure, group: "structures", action: "web"};
        return {page: AppState.Page.Experiment, group: "experiments",
                action: kind === "data" ? "dataWeb" : "experimentWeb"};
    }

    function origin() {
        const fixture = SettingsProof.fileObservation(mailbox, "web-address-origin");
        verify(fixture.exists, "The address fixture supplies its own loopback server address");
        const origin = fixture.text.trim();
        verify(/^http:\/\/127\.0\.0\.1:[0-9]+$/.test(origin),
               "The production web load is sent only to the loopback test server");
        return origin;
    }

    function addressField(dialog) {
        const fields = Render.descendants(dialog.contentItem).filter(
            item => item.visible && typeof item.selectAll === "function" && item.readOnly === false);
        compare(fields.length, 1, "The address window has one editable input");
        return fields[0];
    }

    function storageControls(dialog) {
        return Render.descendants(dialog.contentItem).filter(item => item.visible &&
            typeof item.checked === "boolean" && /\b(copy|link)\b.*\b(data|pattern|project)\b/i.test(item.text ?? ""));
    }

    function openAddress(kind, adding = false) {
        const menu = loadMenu(Object.assign(route(kind), {adding}));
        const actions = Array.from({length: menu.count}, (_, index) => menu.itemAt(index));
        const addresses = actions.filter(item => item.text === "From web address…");
        compare(addresses.length, 1, "The production menu has one distinct action for a web address");
        verify(!actions.some(item => /^From web…$/.test(item.text)),
               "The separate address action replaces the old combined From web entry");
        if (kind !== "data")
            verify(Render.texts(addresses[0].contentItem).some(item => item.text === "Link to a file or folder"),
                   "The structure and experiment address actions describe the link they accept");
        click(addresses[0]);
        let dialog;
        tryVerify(() => {
            settle();
            dialog = Probe.objectsWithProperty(app, "opened").find(
                item => item.opened && item.contentItem && /web address/i.test(item.title ?? ""));
            return dialog !== undefined;
        }, 4000, "From web address opens its own window");
        addressField(dialog);
        const items = Render.descendants(dialog.contentItem).filter(item => item.visible);
        verify(!items.some(item => typeof item.clicked === "function" &&
                    /\bsearch\b/i.test((item.text ?? "") + " " + (item.objectName ?? ""))),
               "The web address has no search action");
        verify(!items.some(item => typeof item.contentY === "number" &&
                    typeof item.count === "number" && (item.model !== undefined || item.sourceModel !== undefined)),
               "The address-only window has no results list, even when it is empty");
        const storage = storageControls(dialog);
        compare(storage.map(item => item.text), kind === "data" ? ["Copy data into the project"] : [],
                "Only measured data asks where to store the download");
        verify(findChild(dialog.footer, "webAddress.cancel")?.visible &&
               findChild(dialog.footer, "webAddress.ok")?.visible,
               "The address window offers both Cancel and OK");
        return dialog;
    }

    function submitAddress(dialog, address) {
        const field = addressField(dialog);
        field.forceActiveFocus();
        field.selectAll();
        keyClick(Qt.Key_Backspace);
        verify(SettingsProof.type(field, address), "The web address is entered through the real input");
        compare(field.text, address, "The field preserves the independently authored address");
        click(findChild(dialog.footer, "webAddress.ok"));
    }

    function openChoice(name, title) {
        let dialog;
        tryVerify(() => {
            settle();
            dialog = Probe.objectsWithProperty(app, "objectName").find(
                item => item.objectName === name && item.opened);
            return dialog !== undefined;
        }, 6000, "The downloaded data reaches the real " + title + " dialog");
        const shown = Probe.objectsNamed(app, name).filter(item => item.opened);
        compare(shown.length, 1, "The data delivery opens exactly one matching dialog");
        compare(dialog.title, title, "The question counts the patterns or files returned by the fixture");
        return dialog;
    }

    function verifyDatasetChoices(question) {
        const choices = Render.descendants(question.contentItem)
            .filter(item => item.visible && OnboardingProbe.inheritsType(item, "QQuickRadioButton"));
        compare(choices.map(item => item.text),
                ["One experiment per file", "One experiment, the files as a scan",
                 "One experiment per file name pattern, each a scan"],
                "The one datasets dialog lists exactly the three experiment organizations");
    }

    function prepareMeasured() {
        resetProject(false);
        const project = Session.project;
        verify(project.createStructure(), "The measured address starts with a private structure");
        verify(project.createExperiment(), "The powder experiment is ready to receive web data");
        const location = Session.projectDirectoryUrl(project.path);
        verify(String(location).startsWith("file:"), "The measured address starts in a project with an owned folder");
        settle();
        return location;
    }

    function check_database_data() {
        return [{tag: "structure"}, {tag: "experiment"}, {tag: "data"}];
    }

    function check_database(data) {
        resetProject();
        const selector = openOnline(route(data.tag));
        const sources = Array.from({length: selector.count}, (_, index) => selector.textAt(index));
        verify(sources.includes("EasyDiffraction Database"), "The database action still exposes its collection");
        verify(!sources.some(source => /web address/i.test(source)),
               "The database selector offers collections without a Web address source");
        verify(onlineControl("search").visible, "The online database retains its search action");
    }

    function check_wrong_address_data() {
        return check_database_data();
    }

    function check_wrong_address(data) {
        resetProject();
        const dialog = openAddress(data.tag);
        const suffix = {structure: "cif", experiment: "edi", data: "xye"}[data.tag];
        const address = origin() + "/missing." + suffix;
        submitAddress(dialog, address);
        let reason;
        tryVerify(() => {
            settle();
            reason = Render.texts(dialog.contentItem).find(
                item => /\bno (?:file|folder)\b.*\b(?:found|exists)\b/i.test(item.text) ||
                        /\b(?:file|folder)\b.*\b(?:not found|does not exist)\b/i.test(item.text) ||
                        /\b(?:cannot|could not)\s+find\b.*\b(?:file|folder)\b/i.test(item.text));
            return reason !== undefined;
        }, 5000, "A missing file displays a plain-language explanation in the address window");
        verify(dialog.opened, "A refused address leaves the address window open for correction");
        const field = addressField(dialog);
        compare(field.text, address, "The refused address stays entered for correction");
        const root = dialog.contentItem;
        const fieldBottom = field.mapToItem(root, 0, field.height).y;
        const noteTop = reason.mapToItem(root, 0, 0);
        const fieldLeft = field.mapToItem(root, 0, 0).x;
        verify(noteTop.y >= fieldBottom - 1 && noteTop.x >= fieldLeft - 1 && noteTop.x < fieldLeft + field.width,
               "The failure explanation is drawn under the address field");
        const storage = storageControls(dialog)[0];
        if (storage !== undefined)
            verify(reason.mapToItem(root, 0, reason.height).y <= storage.mapToItem(root, 0, 0).y + 1,
                   "The missing address explanation is placed before the storage option");
        dialog.reject();
    }

    function check_series_data() {
        return [
            {tag: "linked-all", copy: false, first: false},
            {tag: "copied-all", copy: true, first: false},
            {tag: "linked-first", copy: false, first: true},
            {tag: "copied-first", copy: true, first: true}
        ];
    }

    function check_series(data) {
        const location = prepareMeasured();
        const address = origin() + "/" + data.tag + "/series_two_theta.h5";
        const dialog = openAddress("data");
        const storage = storageControls(dialog)[0];
        if (storage.checked !== data.copy)
            click(storage);
        compare(storage.checked, data.copy, "The first question takes the requested copy or link choice");
        const project = Session.project;
        const oldLoad = project.startedDataLoad();
        submitAddress(dialog, address);
        const patterns = openChoice("datasets.fileSeries", "Load 3 patterns as");
        const choice = findChild(patterns.contentItem, data.first ? "datasets.fileSeries.first" : "datasets.fileSeries.all");
        verify(choice?.visible && choice.enabled, "The requested pattern choice is offered for this file");
        click(choice);
        compare(storageControls(patterns).length, 0, "Load N patterns as never repeats the storage question");
        click(patterns.standardButton(Dialog.Ok));

        const options = findChild(app, "dataLoad.options");
        const counts = () => Probe.rows(project.currentExperiment.pattern).map(row => row.intensityMeas);
        const published = () => JSON.stringify(counts()) === JSON.stringify([9, 16, 25, 36]) &&
                                project.startedDataLoad() !== oldLoad && !project.loadingData;
        tryVerify(() => {
            settle();
            return (options && options.opened) || published();
        }, 8000, "The selected pattern route reaches measured-data options or directly publishes the load");
        if (options && options.opened) {
            compare(storageControls(options).length, 0, "Load measured data also keeps the first storage answer");
            click(options.standardButton(Dialog.Ok));
        }
        tryVerify(published, 8000, "The selected route publishes the first pattern's independently authored counts");
        compare(project.scan, !data.first, "The chosen pattern route either loads a scan or only its first pattern");
        if (!data.first)
            compare(project.experiments.count, 3, "The scan exposes all three authored patterns");

        const experimentFile = "experiments/" + project.currentExperiment.name + ".edi";
        // A save asked for during the load's calculation is written when it ends (ADR-0149).
        verify(Session.save() || Session.lastError === "",
               "The downloaded data save with the originally selected storage mode: " + Session.lastError);
        tryVerify(() => {
            settle();
            return !project.modified;
        }, 15000, "The save asked for after the load reaches the project folder");
        const saved = SettingsProof.text(location, experimentFile);
        verify(saved.length > 0, "The saved experiment contains the downloaded data reference or observations");
        const remoteLink = /^_data_source\.url\s+([^\n]+)$/m.exec(saved);
        if (!data.copy) {
            verify(remoteLink !== null && remoteLink[1].includes(address), "The first answer keeps the exact remote link");
        } else {
            const path = /^_data_source\.path\s+([^\n]+)$/m.exec(saved);
            const relative = path === null ? "" : path[1].trim().replace(/^['"]|['"]$/g, "");
            verify(remoteLink === null && (saved.includes("_data.intensity_meas") ||
                   (relative !== "" && !relative.startsWith("/") && !relative.includes("..") &&
                    SettingsProof.fileObservation(location, relative).exists)),
                   "The first answer stores the chosen patterns in the project");
        }
    }

    function check_measured_folder() {
        prepareMeasured();
        const address = origin() + "/folder/";
        submitAddress(openAddress("data"), address);
        const question = openChoice("datasets.choice", "Load 3 datasets as");
        // A web folder formerly selected Joint when opened as separate experiments.
        verifyDatasetChoices(question);
        const separate = findChild(question.contentItem, "datasets.separate");
        click(separate);
        MeasuredLoad.run(this, app, Session.project, () => click(question.standardButton(Dialog.Ok)));
        compare(Session.project.analysis.fittingMode, "single",
                "One experiment per downloaded file starts Analysis in Single");
    }
}
