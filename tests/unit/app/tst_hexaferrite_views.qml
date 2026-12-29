// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui

TestCase {
    id: test
    name: "HexaferriteViews"
    when: windowShown
    property var app

    Component { id: windowFactory; Main {} }

    function init() {
        Session.closeProject();
        Preferences.resetToDefaults();
        app = windowFactory.createObject(null, {width: 1280, height: 800, visible: true});
        verify(app !== null, "The view checks need the real workflow window");
        openTutorial();
    }

    function openTutorial() {
        const archive = Probe.repoUrl("website/surfaces/docs/assets/lessons/hexaferrite_superhrpd.zip");
        verify(Session.openProject(archive), "The owner's four-pattern hexaferrite case opens from the tutorial archive: " + Session.lastError);
        compare(Session.project.experiments.count, 4, "The opened case has the four measured patterns in the task brief");
    }

    function cleanup() {
        Session.closeProject();
        if (app)
            app.destroy();
        app = null;
        Preferences.resetToDefaults();
    }

    function test_unchanged_report_survives_switching_pages() {
        const folder = SettingsProof.childUrl(SettingsProof.emptyDirectory(), "full-report-project");
        verify(Session.saveAs(folder), "Copy the complete four-pattern tutorial archive to a private writable project");
        tryVerify(() => SettingsProof.fileObservation(folder, "project.edi").exists &&
                  Session.project && !Session.project.calculating, 15000,
                  "All tutorial measurements are available in the private project before observing the report");
        // The tutorial's project.edi supplies the title and description. It has no author, so add one through
        // the public project property before any Report has been opened.
        const expectedTitle = "SrCo₂Fe₁₆O₂₇ and CoFe₂O₄ · SuperHRPD and synchrotron";
        const expectedAuthors = "Ada Example and Lin Example";
        const expectedSummary = "Joint neutron time-of-flight and synchrotron X-ray powder diffraction";
        Session.project.authors = expectedAuthors;
        const tablesReady = record => record.categories && record.categories.some(category =>
            category.rows.length > 0 || (category.table?.row_count ?? category.table?.rows?.length ?? 0) > 0);
        const plain = text => text.replace(/\u00a0/g, " ").replace(/\u2060/g, "");
        const opening = Date.now();
        let initialFrame, completeFrame;
        const observeFrame = () => {
            const preview = Ui.control(Probe, app, "report.preview");
            if (!preview || completeFrame)
                return;
            // Observe as its leading content enters the viewport during the swipe.
            const at = preview.mapToItem(app.contentItem, Math.min(preview.width / 4, 80), 12);
            if (at.x < 0 || at.x >= app.contentItem.width || at.y < 0 || at.y >= app.contentItem.height)
                return;
            const title = findChild(preview, "report.preview.title");
            const text = Render.texts(preview).filter(Ui.rendered).map(item => plain(item.text));
            const frame = {
                elapsed: Date.now() - opening,
                title: title && Ui.rendered(title) ? plain(title.text) : "",
                authors: text.includes(expectedAuthors),
                summary: text.includes(expectedSummary),
                heading: text.some(line => /Project summary$/.test(line)),
                tables: (preview.model.experiments ?? []).some(tablesReady)
            };
            if (!initialFrame)
                initialFrame = frame;
            if (frame.title === expectedTitle && frame.authors && frame.summary && frame.heading)
                completeFrame = frame;
        };
        app.frameSwapped.connect(observeFrame);
        try {
            Ui.click(test, Probe, app, "appBar.tab.report");
            tryVerify(() => initialFrame !== undefined, 15000, "A rendered frame brings the real Report preview into view");
            if (!completeFrame) {
                // Continue observing only to report how long the incomplete frame was visible.
                for (const until = Date.now() + 3000; !completeFrame && Date.now() < until;)
                    wait(50);
            }
        } finally {
            app.frameSwapped.disconnect(observeFrame);
        }
        console.info("HEXAFERRITE_REPORT_FRAMES " + JSON.stringify({first: initialFrame, complete: completeFrame ?? null}));
        compare(initialFrame.title, expectedTitle, "The first rendered Report frame paints the authored title");
        verify(initialFrame.authors && initialFrame.summary && initialFrame.heading,
               "The first rendered Report frame paints the authors and Project summary");
        verify(!initialFrame.tables, "The first populated header arrives before the experiment tables");
        tryVerify(() => Ui.control(Probe, app, "report.preview") !== null && !Ui.moving(app.contentItem),
                  15000, "Opening the Report tab brings the actual preview into the stationary viewport");
        const top = Ui.control(Probe, app, "report.preview");
        const original = Ui.page(app).item;
        const patternName = /^report\.pattern\.\d+$/;
        const patterns = () => Render.descendants(top).filter(item => patternName.test(item.objectName));
        compare(patterns().length, 0, "Opening at the title leaves offscreen pattern charts unbuilt");
        const heading = showTypeTable(top, "high_angle", "neutron", /^time[- ]of[- ]flight$/);
        checkDataExcluded(top);
        const records = top.model.experiments ?? [];
        verify(["low_angle", "ninety_degree", "sxrd"].some(name => !records.some(record =>
            record.id === name && tablesReady(record))),
               "Review 9 F4: at least one later bank's report tables remain unbuilt when the first is usable");
        top.contentY = heading.mapToItem(top.contentItem, 0, 0).y;
        let first;
        tryVerify(() => {
            first = patterns().find(item => Ui.rendered(item));
            return first !== undefined;
        }, 15000, "Scrolling to a measured bank constructs its visible pattern chart");
        Ui.click(test, Probe, app, "appBar.tab.analysis", true);
        tryVerify(() => Ui.page(app).item !== original, 5000, "Navigating away selects a different workflow page");
        Ui.click(test, Probe, app, "appBar.tab.report", true);
        tryVerify(() => Ui.control(Probe, app, "report.preview") !== null, 15000,
                  "The unchanged Report is visible again");
        compare(Ui.page(app).item, original, "Reopening an unchanged Report keeps its page instance");
        compare(Ui.control(Probe, app, "report.preview"), top,
                "Reopening an unchanged Report keeps the rendered preview instance");
        tryVerify(() => patterns().some(item => item === first), 2000,
                  "Reopening an unchanged Report reuses the already rendered pattern chart");

        // Model updates group prepared parts. The worker builds one part at a time, so the first part can already be
        // in progress when the view changes. Check that allowance and the order between updates.
        Ui.click(test, Probe, app, "appBar.tab.project", true);
        Session.closeProject();
        openTutorial();
        const liveReport = Session.project.report;
        verify(liveReport.hidden.includes("data"), "Contents excludes measured Data on the fresh preview");
        Ui.click(test, Probe, app, "appBar.tab.report");
        let preview;
        tryVerify(() => (preview = Ui.control(Probe, app, "report.preview")) && preview !== top, 10000,
                  "A new tutorial open exposes a fresh Report preview");
        const requested = bankHeading(preview, "sxrd");
        const reportParts = model => [...(model.structures ?? []), ...(model.experiments ?? [])];
        const layoutOrder = reportParts(preview.model).map(record => record.id);
        verify(!reportParts(liveReport.model).some(tablesReady),
               "The last bank can be selected from the layout before any structure or bank table is prepared");
        const preparedBatches = [];
        let readyParts = [];
        const recordReady = () => {
            const published = reportParts(liveReport.model).filter(tablesReady).map(record => record.id);
            const added = published.filter(id => !readyParts.includes(id));
            if (added.length > 0)
                preparedBatches.push(added);
            readyParts = published;
        };
        liveReport.modelChanged.connect(recordReady);
        try {
            preview.contentY = requested.mapToItem(preview.contentItem, 0, 0).y;
            showTypeTable(preview, "sxrd", /^x[- ]ray$/, /^constant wavelength$/);
            tryVerify(() => readyParts.length === layoutOrder.length, 5000,
                      "The first report publishes prepared tables for every part");
            const preparedParts = [].concat(...preparedBatches);
            compare(preparedParts.sort(), [...layoutOrder].sort(),
                    "Each Report part becomes ready exactly once across the updates");
            const visibleBatch = preparedBatches.findIndex(batch => batch.includes("sxrd"));
            verify(visibleBatch >= 0, "The Report publishes the visible bank's prepared tables");
            const beforeVisible = [].concat(...preparedBatches.slice(0, visibleBatch));
            verify(beforeVisible.length <= 1,
                   "Only one part already in progress may appear in an update before the visible bank");
            const otherParts = layoutOrder.filter(id => id !== "sxrd");
            let nextPart = 0;
            for (const batch of preparedBatches) {
                const added = batch.filter(id => id !== "sxrd");
                const expected = otherParts.slice(nextPart, nextPart + added.length);
                compare(added.sort(), expected.sort(),
                        "Updates publish successive groups of non-visible parts in report order");
                nextPart += added.length;
            }
            checkDataExcluded(preview);
        } finally {
            liveReport.modelChanged.disconnect(recordReady);
        }
    }

    function bankHeading(preview, bank) {
        let heading;
        tryVerify(() => {
            heading = Render.texts(preview).find(item =>
                /^\d+\.\d+\./.test(item.text) && item.text.trim().endsWith(" " + bank));
            return !!heading;
        }, 15000, "The Report layout exposes the navigable bank heading for " + bank);
        return heading;
    }

    function showTypeTable(preview, bank, probe, beam) {
        const heading = bankHeading(preview, bank);
        preview.contentY = heading.mapToItem(preview.contentItem, 0, 0).y;
        let slot;
        tryVerify(() => {
            slot = Render.descendants(heading.parent).find(item =>
                /^report\.experiments\./.test(item.objectName) && item.modelData?.id === "experiment_type");
            return !!slot;
        }, 15000, "Report publishes Experiment type for the requested measured bank " + bank);
        preview.contentY = slot.mapToItem(preview.contentItem, 0, 0).y;
        tryVerify(() => {
            const names = Render.texts(slot).filter(item => Ui.rendered(item))
                .map(item => item.text.replace(/[\s\u2060]+/g, " ").trim().toLowerCase());
            return names.includes("powder") &&
                names.some(text => typeof probe === "string" ? text === probe : probe.test(text)) &&
                names.some(text => beam.test(text));
        }, 5000, "The actual visible table describes the authored powder experiment for " + bank);
        return heading;
    }

    function checkDataExcluded(preview) {
        const data = (preview.model.contents ?? []).find(category => category.key === "data");
        verify(data && !data.included, "The Report's Contents explicitly excludes measured Data");
        verify(!(preview.model.experiments ?? []).some(record =>
                   record.categories.some(category => category.id === "data")),
               "The preview prepares no published measured-data category while Contents excludes it");
        verify(!Render.descendants(preview).some(item => item.modelData?.id === "data"),
               "An excluded measured-data category does not create even an offscreen table or slot");
    }

    function dataCategory(record) {
        return record?.categories.find(category => category.id === "data" &&
            (category.table.row_count ?? category.table.rows.length) > 0);
    }

    function experimentType(record) {
        return record?.categories.find(category => category.id === "experiment_type" && category.rows.length > 0);
    }

    function scrollToBank(preview, name) {
        const heading = bankHeading(preview, name);
        const offset = heading.mapToItem(preview.contentItem, 0, 0).y;
        preview.contentY = offset;
        verify(Math.abs(preview.contentY - offset) < 1,
               "The actual Report viewport jumps to the heading of " + name);
    }

    // Review 11 F3: a completed, currently visible Report refreshes in place.
    function test_data_refresh_publishes_the_current_bank_first_data() {
        return [{tag: "stay-on-last", jump: false}, {tag: "jump-while-refreshing", jump: true}];
    }

    function test_data_refresh_publishes_the_current_bank_first(data) {
        const names = ["high_angle", "low_angle", "ninety_degree", "sxrd"];
        Ui.click(test, Probe, app, "appBar.tab.report");
        const report = Session.project.report;
        let preview;
        tryVerify(() => (preview = Ui.control(Probe, app, "report.preview")) !== null, 15000,
                  "The real Report preview opens for the four measured tutorial banks");
        scrollToBank(preview, "high_angle");
        showTypeTable(preview, "high_angle", "neutron", /^time[- ]of[- ]flight$/);
        tryVerify(() => report.complete && names.every(name => experimentType(
            preview.model.experiments.find(record => record.id === name))), 30000,
                  "The initial generation publishes every bank after starting in an earlier bank");
        checkDataExcluded(preview);
        const oldTypes = {};
        for (const record of preview.model.experiments)
            oldTypes[record.id] = JSON.stringify(experimentType(record));

        Ui.expandGroup(test, Probe, app, "group.reportContents", true);
        scrollToBank(preview, "sxrd");
        let box;
        tryVerify(() => (box = Ui.control(Probe, app, "report.contents.data")) && box.enabled &&
                  !box.checked, 5000, "The real Data checkbox is initially unchecked while the last bank is in view");
        const firstPublications = [];
        const observed = new Set();
        const priority = data.jump ? "ninety_degree" : "sxrd";
        let jumped = false;
        const jump = () => {
            if (data.jump && !jumped) {
                jumped = true;
                scrollToBank(preview, priority);
            }
        };
        const observe = () => {
            if (report.hidden.includes("data"))
                return;
            const banks = report.model.experiments ?? [];
            const newData = banks.filter(record => dataCategory(record) && !observed.has(record.id));
            if (newData.length > 0) {
                const old = {};
                for (const record of banks.filter(record => !dataCategory(record)))
                    old[record.id] = JSON.stringify(experimentType(record));
                firstPublications.push({banks: newData.map(record => record.id), old});
                newData.forEach(record => observed.add(record.id));
            }
        };
        report.modelChanged.connect(observe);
        // The viewport move follows the user's checkbox action even if its first
        // new bank is already running. A completed unrelated bank must not overtake it.
        const requestJump = () => {
            if (!report.hidden.includes("data"))
                Qt.callLater(jump);
        };
        report.hiddenChanged.connect(requestJump);
        try {
            Ui.click(test, Probe, app, "report.contents.data", true);
            tryVerify(() => firstPublications.some(batch => batch.banks.includes(priority)), 30000,
                      "The requested visible bank publishes its newly included measured Data");
            if (data.jump)
                verify(jumped, "The real viewport changes while the Data refresh is being requested");
            const state = firstPublications.find(batch => batch.banks.includes(priority));
            if (data.jump) {
                const redirected = firstPublications.find(batch => batch.banks.some(name => name !== "sxrd"));
                compare(redirected.banks.filter(name => name !== "sxrd"), [priority],
                        "After the viewport jump the new target gets priority over earlier offscreen banks");
            } else {
                compare(firstPublications[0].banks, [priority],
                        "The last visible bank publishes before any earlier bank from the preceding generation");
            }
            compare(state.banks, [priority], "The visible bank gets a separate early publication");
            for (const name of names.filter(name => name !== priority && (!data.jump || name !== "sxrd")))
                compare(state.old[name], oldTypes[name],
                        "While the visible bank updates, its offscreen peer retains the earlier Experiment type: " + name);

            const dataSlot = () => {
                const heading = Render.texts(preview).find(item =>
                    /^\d+\.\d+\./.test(item.text) && item.text.trim().endsWith(" " + priority));
                return Render.descendants(heading?.parent).find(item => item.modelData?.id === "data");
            };
            const showData = slot => {
                if (!slot)
                    return false;
                const at = slot.mapToItem(preview, 0, 0).y;
                if (at >= 0 && at < preview.height / 2)
                    return slot.status === Loader.Ready && slot.item !== null;
                const steps = Math.max(1, Math.min(4, Math.floor(Math.abs(at) / (preview.height / 2))));
                // Use the preview gutter so a pattern plot does not consume the wheel.
                mouseWheel(preview, 8, preview.height / 2, 0, (at < 0 ? 120 : -120) * steps);
                return false;
            };
            tryVerify(() => showData(dataSlot()), 15000, "Real wheel input brings the refreshed Data slot and its heading into the viewport");
            // These counts come from the measured loops in the committed tutorial ZIP.
            const expectedPoints = priority === "sxrd" ? "147500" : "9951";
            tryVerify(() => {
                const slot = dataSlot();
                if (!showData(slot) || !Ui.rendered(slot.item))
                    return false;
                const text = Render.texts(slot.item).filter(Ui.rendered).map(item =>
                    item.text.replace(/[,\s\u2060]+/g, ""));
                return text.some(token => /\bData$/.test(token) || /\.Data$/.test(token)) &&
                    text.includes("Points") && text.includes(expectedPoints);
            }, 15000, "The requested bank paints the Data heading and the authored point count in the real preview");
            tryVerify(() => names.every(name => dataCategory(
                report.model.experiments.find(record => record.id === name))), 30000,
                      "The remaining banks eventually publish their measured data too");
        } finally {
            report.modelChanged.disconnect(observe);
            report.hiddenChanged.disconnect(requestJump);
        }
    }

    function test_report_refresh_remaps_the_visible_section_after_experiment_removal_data() {
        return [
            {tag: "earlier-bank", remove: "high_angle", again: false},
            {tag: "second-edit", remove: "high_angle", again: true},
            {tag: "visible-bank", remove: "low_angle", again: false, viewed: "low_angle"}
        ];
    }

    function test_report_refresh_remaps_the_visible_section_after_experiment_removal(data) {
        const project = Session.project;
        const report = project.report;
        Ui.click(test, Probe, app, "appBar.tab.report");
        let preview;
        tryVerify(() => (preview = Ui.control(Probe, app, "report.preview")) && report.complete &&
                  preview.model.experiments?.length === 4, 30000,
                  "The Report starts with the completed four-bank preview");
        checkDataExcluded(preview);
        const viewed = data.viewed ?? "sxrd";
        if (data.viewed)
            showTypeTable(preview, viewed, "neutron", /^time[- ]of[- ]flight$/);
        else
            showTypeTable(preview, viewed, /^x[- ]ray$/, /^constant wavelength$/);
        verify(preview.contentY > 1, "The retained Report was read away from the title");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        tryCompare(report, "active", false, 5000, "Leaving Report makes the retained preview inactive");

        const hasExperiment = name => Probe.rows(project.experiments).some(row =>
            row.name === name || row.blockName === name);
        const confirmRemoval = name => {
            const index = Probe.rows(project.experiments).findIndex(row =>
                row.name === name || row.blockName === name);
            verify(index >= 0, "The ordinary experiment list has the bank to remove: " + name);
            project.removeExperiment(index);
            const confirmation = Ui.experimentDialog(test, app, "experiments.removeData");
            confirmation.accept();
            tryVerify(() => !Ui.itemsWithProperty(Ui.windowRoot(app), "owner").some(item =>
                item.owner?.objectName === "experiments.removeData" && item.owner.visible), 5000,
                      "The confirmed removal dialog leaves the pointer path before returning to Report");
        };
        const remove = name => {
            confirmRemoval(name);
            tryVerify(() => !hasExperiment(name), 5000,
                      "Confirming removal takes the named measured bank out of the model");
        };
        const prior = ["high_angle", "low_angle", "ninety_degree", "sxrd"];
        const experimentPageShows = names => {
            const table = Ui.control(Probe, app, "experiments.list");
            return table && table.count === names.length && names.every((name, index) => {
                const row = table.itemAtIndex(index);
                const cell = row && findChild(row, "experiments.name." + index);
                return cell && Ui.rendered(cell) && cell.value === name;
            });
        };
        if (data.viewed) {
            confirmRemoval("sxrd");
            const refusal = findChild(app, "refusal.dialog");
            verify(refusal, "The app has a visible change diagnostic surface");
            tryCompare(refusal, "opened", true, 15000,
                       "The rejected synchrotron removal opens the actual change diagnostic");
            tryVerify(() => !project.calculating && project.readyForEdit() && hasExperiment("sxrd"), 15000,
                      "The refused synchrotron removal is rolled back before judging the final diagnostic");
            const message = findChild(refusal.contentItem, "refusal.dialog.message");
            tryVerify(() => message && Ui.rendered(message) && /change was undone/i.test(message.text) &&
                      /alias ['‘]sx_width_u['’]/i.test(message.text) && /sxrd\.[\w.]*broad_gauss_u/i.test(message.text),
                      5000, "The final visible rollback diagnostic explains the referenced sx_width_u alias: " + (message?.text ?? ""));
            refusal.close();
            tryCompare(refusal, "visible", false, 5000, "The rollback diagnostic closes before the next removal");
            tryVerify(() => !project.calculating && project.readyForEdit() &&
                      hasExperiment("sxrd") && experimentPageShows(prior), 15000,
                      "After rollback the synchrotron bank remains in the project and on the Experiment page");
        }
        remove(data.remove);
        tryVerify(() => !project.calculating && project.readyForEdit(), 15000,
                  "The first ordinary edit settles while Report is away");
        if (data.viewed) {
            const remaining = prior.filter(name => name !== data.remove);
            tryVerify(() => !hasExperiment(data.remove) && experimentPageShows(remaining), 5000,
                      "The accepted removal is settled in the project and the viewed bank is gone from the Experiment page");
        }
        report.setIncluded("data", true);
        tryVerify(() => !report.hidden.includes("data"), 5000,
                  "The next generation's Data categories distinguish it from the old preview");
        const retained = prior.filter(name => name !== data.remove && (!data.again || name !== "low_angle"));
        let second = false;
        const publications = [];
        const record = () => {
            const banks = (report.model.experiments ?? []).filter(dataCategory).map(row => row.id);
            if (banks.length)
                publications.push({banks, second});
        };
        const editAgain = () => {
            if (!data.again || second || !report.active)
                return;
            verify(publications.length === 0, "The second edit is requested while the activated refresh still shows the old Data setting");
            remove("low_angle");
            verify(!publications.some(row => row.banks.length === 3),
                   "The second edit takes effect before the first refreshed report finishes");
            second = true;
        };
        const requestEdit = () => {
            if (data.again && report.active)
                Qt.callLater(editAgain);
        };
        report.modelChanged.connect(record);
        report.activeChanged.connect(requestEdit);
        try {
            let tab;
            tryVerify(() => (tab = Ui.control(Probe, app, "appBar.tab.report"))?.enabled, 5000,
                      "The Report tab is available after the experiment removal");
            tab.click();
            tryCompare(report, "active", true, 5000,
                       "Returning through the Report tab activates the new bank layout");
            if (data.again)
                tryVerify(() => second, 5000, "A second ordinary edit supersedes the refresh already requested on return");
            tryVerify(() => publications.some(row => !data.again || row.second), 30000,
                      "The returning Report publishes Data from its current layout");
            if (data.viewed) {
                tryVerify(() => {
                    preview = Ui.control(Probe, app, "report.preview");
                    const records = preview?.model.experiments ?? [];
                    return !hasExperiment(viewed) && records.length === retained.length &&
                        records.every(record => retained.includes(record.id)) &&
                        !Render.texts(preview).some(item =>
                            /^\d+\.\d+\./.test(item.text) && item.text.trim().endsWith(" " + viewed));
                }, 10000, "The current project and Report page no longer contain the removed viewed bank");
                tryVerify(() => preview.contentY <= 1 && Ui.rendered(findChild(preview, "report.preview.title")),
                          10000, "Removing the viewed bank falls back to the start of the actual preview");
            } else {
                const first = publications.find(row => !data.again || row.second);
                compare(first.banks, ["sxrd"],
                        "The surviving visible bank is published first by name after the earlier bank changes the list");
                const heading = bankHeading(preview, "sxrd");
                tryVerify(() => Render.descendants(heading.parent).some(slot =>
                    slot.modelData?.id === "experiment_type" &&
                    Render.texts(slot).some(item => Ui.rendered(item) &&
                        /constant wavelength/i.test(item.text.replace(/[\s\u2060]+/g, " ")))), 10000,
                          "The rebuilt Report keeps the surviving bank's actual Experiment type section in view");
            }
            tryVerify(() => {
                const records = report.model.experiments ?? [];
                return records.length === retained.length && records.every(record =>
                    retained.includes(record.id) && dataCategory(record));
            }, 30000, "The complete preview belongs to the newest bank list and its real Data categories");
            if (data.again)
                verify(publications.filter(row => row.second).every(row => !row.banks.includes("low_angle")),
                       "No Data from the superseded bank list is published after the second edit");
        } finally {
            report.modelChanged.disconnect(record);
            report.activeChanged.disconnect(requestEdit);
        }
    }

    // Review 13 F5 — a retained bank can lose the exact category the reader was viewing.
    function test_report_removed_category_returns_to_its_bank_heading_data() {
        return [{tag: "data", contents: "data", category: "data", title: /Data$/},
                {tag: "reflections", contents: "reflections", category: "refln", title: /Reflections$/i}];
    }

    function test_report_removed_category_returns_to_its_bank_heading(data) {
        const bank = "ninety_degree";
        const report = Session.project.report;
        report.setIncluded(data.contents, true);
        Ui.click(test, Probe, app, "appBar.tab.report");
        Ui.expandGroup(test, Probe, app, "group.reportContents");
        let preview;
        tryVerify(() => (preview = Ui.control(Probe, app, "report.preview")) !== null, 15000,
                  "The category anchor is read in the actual preview");
        const heading = bankHeading(preview, bank);
        let slot;
        tryVerify(() => {
            slot = Render.descendants(heading.parent).find(item => item.modelData?.id === data.category);
            return report.complete && slot;
        }, 30000, "The measured bank has its independently selected Report category");
        preview.contentY = slot.mapToItem(preview.contentItem, 0, 0).y;
        tryVerify(() => slot.item && Render.texts(slot.item).some(item =>
            Ui.rendered(item) && data.title.test(item.text)), 10000,
                  "The actual category heading is in view before turning it off");
        verify(Math.abs(heading.mapToItem(preview, 0, 0).y) > 2,
               "The category's scroll position differs from the bank heading");
        const oldOrder = preview.model.experiments.map(record => record.id);
        const checkbox = "report.contents." + data.contents;
        verify(Ui.control(Probe, app, checkbox)?.checked, "Contents initially includes the category in view");
        Ui.click(test, Probe, app, checkbox);
        tryVerify(() => report.hidden.includes(data.contents) &&
                  preview.model.experiments.length === oldOrder.length &&
                  preview.model.experiments.every(record => record.categories.every(category =>
                      category.id !== data.category)), 30000,
                  "A new generation leaves the excluded category out of every measured bank");
        compare(preview.model.experiments.map(record => record.id), oldOrder,
                "The banks stay in their independently established order when only Contents changes");
        tryVerify(() => {
            const current = Render.texts(preview).find(item =>
                /^\d+\.\d+\./.test(item.text) && item.text.trim().endsWith(" " + bank));
            const record = current?.parent;
            return current && record && Ui.rendered(current) && Math.abs(record.mapToItem(preview, 0, 0).y) <= 2 &&
                !Render.descendants(record).some(item => item.modelData?.id === data.category);
        }, 10000, "Removing a viewed table returns to the start of the same named bank");
    }

    function test_report_falls_back_when_the_viewed_structure_loses_its_only_enabled_link() {
        const phase = "CoFe2O4_Synchrotron_0";
        const project = Session.project;
        const report = project.report;
        Ui.click(test, Probe, app, "appBar.tab.report");
        let preview;
        tryVerify(() => (preview = Ui.control(Probe, app, "report.preview")) !== null, 15000,
                  "The Report preview is available before disabling a phase link");
        const heading = bankHeading(preview, phase);
        preview.contentY = heading.mapToItem(preview.contentItem, 0, 0).y;
        tryVerify(() => report.complete && preview.contentY > 1 && Ui.rendered(heading) &&
                  preview.model.structures.some(record => record.id === phase), 30000,
                  "The named synchrotron structure is the visible Report section before the edit");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        tryCompare(report, "active", false, 5000, "Leaving Report retains its currently viewed structure");
        const banks = Probe.rows(project.experiments);
        const active = name => banks.filter(bank => Probe.rows(bank.experiment.linkedStructures).some(link =>
            link.structureId === name && link.enabled));
        const owners = active(phase);
        compare(owners.map(bank => bank.name), ["sxrd"],
                "The tutorial's synchrotron bank is the only enabled link to this structure");
        project.currentExperimentIndex = banks.indexOf(owners[0]);
        const links = project.currentExperiment.linkedStructures;
        const row = Probe.rows(links).findIndex(link => link.structureId === phase);
        verify(row >= 0 && links.setEnabled(row, false), "The ordinary experiment link disables the named phase");
        tryVerify(() => !project.calculating && project.readyForEdit() &&
                  !Probe.rows(links).some(link => link.structureId === phase && link.enabled), 15000,
                  "The calculation settles with the link disabled and the structure still in the project");
        verify(Probe.rows(project.structures).some(structure => structure.name === phase || structure.blockName === phase),
               "Disabling the phase link leaves its editable structure in the project");
        const tab = Ui.control(Probe, app, "appBar.tab.report");
        verify(tab && tab.enabled, "The real Report tab can be reopened after disabling the link");
        tab.click();
        tryVerify(() => report.active && preview.model.structures?.length === 3 &&
                  preview.model.structures.every(record => record.id !== phase), 30000,
                  "The active Report no longer contains the structure with no enabled link");
        tryVerify(() => preview.contentY <= 1 && Ui.rendered(findChild(preview, "report.preview.title")),
                  10000, "A removed structure in view falls back to the start of the actual Report");
    }

    function test_wide_stack_keeps_clearance_at_both_extremes() {
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        const page = Ui.page(app).item;
        const tab = Array.from(page.mainTabs).find(item => item.text === "Stacked");
        verify(tab && tab.enabled, "The real four-pattern experiment offers the Stacked view");
        Ui.click(test, Probe, app, tab.objectName);
        const chart = Render.descendants(page).find(item => item.objectName === "scanView.stacked" && item.shown);
        verify(chart, "The selected Stacked chart is shown on the Experiment page");
        Session.project.patternXAxis = "d_spacing";
        Session.project.stackedSpacing = "wide";
        Preferences.patternYScale = "linear";
        tryCompare(chart.scan, "dShown", true, 15000, "The chart uses the owner's d-spacing axis");
        tryCompare(chart.scan, "loaded", 4, 15000, "Every measured bank loads before inspecting the traces");
        const layer = findChild(chart, "scanView.stacked.layer");
        verify(layer, "The Stacked chart exposes the trace layer for its drawn plot area");
        tryCompare(layer, "drawnDatasetCount", 4, 15000, "The actual plot draws all four measured traces");
        verify(waitForRendering(chart), "Trace bounds are observed after rendering the selected chart");
        const rows = Array.from({length: 4}, (_, index) => layer.rowOf(index));
        const peaks = Array.from({length: 4}, (_, index) => layer.peakOf(index));
        verify(rows.every(Number.isFinite) && peaks.every(Number.isFinite) && layer.height > 0,
               "All drawn trace baselines and peaks have finite coordinates inside a real plot");
        const pixelSpan = (layer.yMax - layer.yMin) / layer.height;
        verify(Math.min(...rows) - layer.yMin >= pixelSpan,
               "The lowest baseline has space for its stroke above the plot's bottom edge");
        verify(layer.yMax - Math.max(...peaks) >= pixelSpan,
               "The tallest displayed peak has space for its stroke below the plot's top edge");
    }

    function test_stacked_draws_four_banks_at_the_minimum_bottom_sidebar_height() {
        // ADR-0103 decision 3 gives the bottom-sidebar layout a minimum of 640 logical pixels.
        app.width = 800;
        app.height = 640;
        tryCompare(app.contentItem, "width", 800, 3000, "The compact window reaches its requested width");
        tryCompare(app.contentItem, "height", 640, 3000, "The compact window reaches its supported minimum height");
        Ui.click(test, Probe, app, "appBar.tab.experiment");
        Ui.waitForWorkflowPage(test, app);
        const page = Ui.page(app).item;
        tryCompare(page, "sideBarBelow", true, 3000, "The experiment uses the bottom sidebar");
        Ui.click(test, Probe, app, "mainArea.tab.stacked");
        let chart;
        tryVerify(() => (chart = Render.descendants(page).find(item =>
                      item.objectName === "scanView.stacked" && item.shown && Ui.rendered(item))),
                  5000, "The selected tab brings the actual Stacked chart into the viewport");
        Session.project.patternXAxis = "d_spacing";
        Session.project.stackedSpacing = "wide";
        Preferences.patternYScale = "linear";
        tryCompare(chart.scan, "loaded", 4, 15000, "All four measured banks finish loading");
        const layer = findChild(chart, "scanView.stacked.layer");
        verify(layer, "The shown chart owns a real plot layer");
        tryVerify(() => layer.height > 0 && layer.drawnDatasetCount === 4 &&
                      [0, 1, 2, 3].every(index => Number.isFinite(layer.peakOf(index))),
                  15000, "All four banks have drawn traces at the supported minimum window height");
        app.update();
        verify(waitForRendering(chart), "The compact Stacked plot reaches a rendered frame");
        const pixelSpan = (layer.yMax - layer.yMin) / layer.height;
        const baselines = [0, 1, 2, 3].map(index => layer.rowOf(index));
        const peaks = [0, 1, 2, 3].map(index => layer.peakOf(index));
        verify(Math.min(...baselines) - layer.yMin >= pixelSpan &&
               layer.yMax - Math.max(...peaks) >= pixelSpan,
               "The compact plot leaves a pixel of clearance at both edges");
    }
}
