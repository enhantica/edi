import QtQuick
import QtQuick.Controls
import QtTest
import edi.app
import EasyApplication.Gui.Style as EaStyle
import EdiAcceptance 1.0
import ReportAcceptance 1.0
import "../../unit/app/UiInteraction.js" as Ui
import "../../unit/app/SaveOutcome.js" as SaveOutcome

Item {
    id: surface
    width: 900
    height: 550
    Component { id: parameters; ParametersGroup { width: 900; tableViewportHeight: 450 } }

    Component { id: momentPanel; AtomSiteMomentGroup { width: 900 } }

    TestCase {
        id: test
        name: "RankDeficiency"
        when: windowShown

        function cleanupTestCase() {
            Session.closeProject();
            Probe.releaseScratchProjects();
        }
        function displayTable(category, name, label, block) {
            const group = createTemporaryObject(parameters, surface, {project: Session.project});
            verify(group !== null && waitForPolish(group), "The production Analysis table lays out");
            const table = Ui.find(group, "parameters.list", true);
            verify(table !== null, "The production parameters view is available");
            table.sourceModel.categoryFilter = category;
            table.sourceModel.variability = ParameterFilterModel.All;
            for (let reason = 1; reason <= 4; ++reason)
                table.sourceModel.setShownGroup(reason, true);
            return () => {
                const index = Probe.rows(table.sourceModel).findIndex(row =>
                    row.name === name && (label === undefined || row.rowLabel === label)
                    && (block === undefined || row.blockName === block));
                verify(index >= 0, "The authored field is present in Analysis");
                table.positionViewAtIndex(index, ListView.Contain);
                tryVerify(() => table.itemAtIndex(index) !== null, 1000,
                          "The actual row is instantiated");
                const error = Ui.find(table.itemAtIndex(index), "parameters.su." + index, true);
                verify(error !== null, "Analysis exposes the field's uncertainty cell");
                return error;
            };
        }

        function noUncertaintyMark(error) {
            const mark = findChild(error, error.objectName.replace(".su.", ".suUndefined."));
            verify(mark !== null, "The uncertainty cell owns the mark of a missing uncertainty");
            return mark;
        }

        // An uncertainty the data cannot give shows the warning icon alone; its reason is the tooltip.
        function checkNoUncertainty(error, message) {
            compare(error.text, "", message + ": the cell holds no word and no number");
            const mark = noUncertaintyMark(error);
            verify(mark.visible, message + ": the warning mark is shown");
            const labels = Array.from(mark.children).filter(item => item.visible && item.text);
            compare(labels.length, 1, message + ": the mark is one icon");
            compare(labels[0].text, EaStyle.Fonts.icon("ed:messages").text, message + ": the icon is the warning");
            compare(labels[0].color, EaStyle.Colors.orange, message + ": the icon has the warning colour");
            verify(labels[0].width > 0 && labels[0].width <= error.width, message + ": the icon fits its cell");
            verify(/s\.u\.|uncertaint/i.test(mark.reason), message + ": the reason speaks of the uncertainty: " + mark.reason);
            mouseMove(surface, 0, 0);
            // The table may still be moving the row into view, so the pointer follows the icon.
            const point = () => mark.mapToItem(surface, mark.width / 2, mark.height / 2);
            const shownTip = () => Array.from(mark.children).map(item => item.item).find(tip => tip?.visible) ?? null;
            tryVerify(() => {
                mouseMove(surface, point().x, point().y);
                return shownTip() !== null;
            }, 3000, message + ": the pointer on the icon at " + point() + " opens its tooltip");
            compare(shownTip().text, mark.reason, message + ": the tooltip gives the reason");
            const value = findChild(error.parent, error.objectName.replace(".su.", ".value."));
            verify(value !== null && /[0-9]/.test(value.text) && !/undetermined|undefined/i.test(value.text),
                   message + ": the value stays a plain number: " + value?.text);
            mouseMove(surface, 0, 0);
        }

        function openDisplayWitness(folder) {
            verify(Session.openProject(Probe.referenceUrl(folder)),
                   "The independent display witness opens");
            tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project),
                      5000, "The measured pattern is ready for its real fit");
        }

        function test_relink_rank_fit() {
            const folder = "rowless-other-file";
            openDisplayWitness(folder);
            const replacement = SettingsProof.localPath(Probe.referenceUrl("replacement-rank-data"));
            verify(Session.project.setDataFolder(replacement),
                   "Link replaces the stored scan folder");
            tryVerify(() => Session.project.readyForEdit() && Session.project.fit.outcome === "",
                      5000, "The linked scan settles with no earlier fit outcome");
            function checkParameters() {
                const terms = Probe.rows(Session.project.parameters).map(row => row.parameter)
                    .filter(p => p.blockName === "experiment" && p.uid === "background.coef");
                compare(terms.length, 2, "The linked scan keeps both background parameters");
                verify(terms.every(p => !p.suUndefined),
                       "The linked template does not display undetermined errors from the former fit");
            }
            checkParameters();
            Session.project.includeDataOnSave = "linked";
            SaveOutcome.verifySave(this, Session, () => Session.save(), "Save writes the new link");
            Session.closeProject();
            openDisplayWitness(folder);
            checkParameters();
        }

        function fitDisplayWitness() {
            Preferences.engineThreads = 1;
            const fit = Session.project.fit;
            tryVerify(() => fit.available, 5000,
                      "The application admits the measured analytic witness");
            const run = signalSpy.createObject(surface, {target: fit, signalName: "runningChanged"});
            verify(run !== null && run.valid, "The fit exposes the new run's state changes");
            fit.start();
            tryVerify(() => run.count >= 2 && !fit.running && fit.outcome !== "",
                      10000, "The new fit runs and publishes its terminal result");
            compare(fit.outcome, "success", "The display uses a successful fit");
            run.destroy();
        }

        // What the data do not tell stands below the results as notes, without their full stop here.
        function notDetermined() {
            return Array.from(Session.project.fit.results.notes).filter(note => note.title === "Not determined").map(note => {
                verify(note.text.endsWith(".") && !note.serious, "The note is an amber sentence: " + note.text);
                return note.text.slice(0, -1);
            });
        }

        function test_fitted_uncertainty_summary() {
            openDisplayWitness("display-project");
            const error = displayTable("background", "coef");
            verify(!noUncertaintyMark(error()).visible,
                   "A free unfitted coefficient has no uncertainty warning");
            fitDisplayWitness();
            const notes = notDetermined();
            compare(notes.filter(text => /no uncertainty/i.test(text) && /coef/i.test(text)).length, 1,
                    "One note names the constant coefficient with fitted zero s.u.: " + notes.join("; "));
            verify(!Probe.rows(Session.project.fit.results).some(item => /undetermined/i.test(item.metric)),
                   "The results table does not say it a second time");
            checkNoUncertainty(error(), "The Analysis uncertainty cell agrees with the fit summary");
        }

        function test_fitted_uncertainty_width() {
            openDisplayWitness("display-project");
            const error = displayTable("background", "coef");
            const before = error().width;
            fitDisplayWitness();
            const coefficient = selectedParameter("experiment", "background.coef");
            verify(coefficient.suUndefined, "The fitted zero s.u. is one the data cannot give");
            waitForRendering(surface, 200);
            compare(error().width, before, "The uncertainty column keeps its width beside the warning icon");
            checkNoUncertainty(error(), "The cell shows the fitted uncertainty warning");
        }

        function checkMomentTooltip() {
            const error = displayTable("atom_site_moment", "crystalaxis_x");
            const group = createTemporaryObject(momentPanel, surface,
                {structure: Session.project.currentStructure, options: Session.project.structureViewOptions});
            verify(group !== null && waitForPolish(group), "The fitted moments table lays out");
            const modulus = findChild(group, "atomSiteMoment.modulus.0");
            verify(modulus !== null, "The oblique fitted moment has a rendered modulus tooltip");
            verify(modulus.uncertaintyReason !== "" && modulus.uncertainty === "",
                   "The propagated modulus has a reason in place of its uncertainty");
            verify(modulus.ToolTip.text.includes(modulus.uncertaintyReason),
                   "The propagated modulus tooltip says why it has no uncertainty: " + modulus.ToolTip.text);
            checkNoUncertainty(error(), "Analysis and the moment tooltip agree on the fitted moment uncertainty");
        }

        function test_fitted_uncertainty_moment() {
            openDisplayWitness("moment");
            fitDisplayWitness();
            checkMomentTooltip();
        }

        function test_zero_scan_moment() {
            openDisplayWitness("scan-moment-zero");
            checkMomentTooltip();
        }

        function test_fitted_uncertainty_reopened_moment() {
            openDisplayWitness("saved");
            checkMomentTooltip();
        }

        function rankAdvice(text) {
            return /cannot determine|do not determine|cannot separate|told apart|rank deficien|fix it|fix one|constrain it/i.test(text);
        }

        function adviceShown(uid = "background.coef") {
            const rows = notDetermined().filter(text => text.includes("the data cannot"));
            const reasons = Probe.rows(Session.project.parameters).map(row => row.parameter)
                .filter(p => p.uid === uid && p.suUndefined).map(p => p.suReason);
            return {rows: rows, reasons: reasons};
        }

        // The count is of the parameters named beside it, so a name that would come twice carries its row and its
        // dataset. `terms` holds the parameters expected, each as [row, dataset].
        function checkNames(value, terms, message, uid) {
            const label = uid.split(".")[1];
            const names = value.split(": the data")[0].split(/,\s+(?![^()]*\))/);
            compare(names.length, terms.length, message + ": as many names as parameters: " + value);
            compare(new Set(names).size, names.length, message + ": each name comes once: " + value);
            for (const [row, dataset] of terms) {
                const own = names.filter(name => {
                    const words = name.split(/[^\w.-]+/);
                    return name.toLowerCase().includes(label) && words.includes(row) && words.includes(dataset);
                });
                compare(own.length, 1, message + ": " + label + " " + row + " of " + dataset + " has a name of its own: " + value);
            }
        }

        function checkAdvice(terms, count, message, uid = "background.coef") {
            const text = "the data cannot separate them: " + count + " of them must be fixed";
            tryVerify(() => Session.project.readyForEdit() && adviceShown().rows.length > 0, 5000, message + ": the results give an advice");
            const shown = adviceShown(uid);
            compare(shown.rows.length, 1, message + ": one line covers all groups");
            verify(shown.rows[0].endsWith(": " + text), message + ": the results give one count for all: " + shown.rows[0]);
            checkNames(shown.rows[0], terms, message, uid);
            compare(shown.reasons.length, terms.length, message + ": none of the named parameters has an s.u.");
            for (const reason of shown.reasons)
                verify(reason.includes("one of " + terms.length + " parameters: " + shown.rows[0]),
                       message + ": each cell's reason gives the names and the count of the results: " + reason);
        }

        // Two banks, each with two coefficients that the data cannot separate: two groups, one to fix in each.
        function checkIndependentGroups(folder) {
            const terms = [["1", "alpha"], ["2", "alpha"], ["1", "omega"], ["2", "omega"]];
            openDisplayWitness(folder);
            fitDisplayWitness();
            checkAdvice(terms, "2", "After the fit");
            const error = displayTable("background", "coef", undefined, "omega");
            checkNoUncertainty(error(), "A coefficient of the second bank");
            compare(noUncertaintyMark(error()).reason, adviceShown().reasons[0], "The warning icon's tooltip gives the count");
            Session.project.undo();
            tryVerify(() => Session.project.readyForEdit() && Session.project.canRedo && adviceShown().rows.length === 0, 5000,
                      "Undo of the fit takes its advice away");
            compare(adviceShown().reasons.length, 0, "Undo of the fit takes the warning off every coefficient");
            Session.project.redo();
            checkAdvice(terms, "2", "After Redo");
            SaveOutcome.verifySave(this, Session, () => Session.save(), "Save writes the fit with two groups");
            Session.closeProject();
            openDisplayWitness(folder);
            // The files keep no count.
            checkAdvice(terms, "at least one", "After reopening");
        }

        function test_independent_groups_joint() { checkIndependentGroups("joint"); }
        function test_independent_groups_pooled() { checkIndependentGroups("pooled"); }

        // Two background terms of one dataset have equal columns: one of the two must be fixed.
        function test_two_terms_of_one_dataset_are_named_apart() {
            openDisplayWitness("near");
            fitDisplayWitness();
            checkAdvice([["1", "experiment"], ["2", "experiment"]], "1", "After the fit");
        }

        // Two phases of one dataset that the pattern cannot tell apart: the scales' names carry their structures.
        function test_scales_of_two_phases_are_named_apart() {
            openDisplayWitness("two-phases");
            fitDisplayWitness();
            checkAdvice([["structure", "experiment"], ["second", "experiment"]], "1", "After the fit", "linked_structure.scale");
        }

        function test_an_atoms_parameter_is_named_with_its_atom() {
            openDisplayWitness("moment");
            fitDisplayWitness();
            compare(adviceShown().rows, ["Co Mx: the data cannot determine it: fix it"],
                    "The results name the moment component with its atom");
        }

        function test_exact_fit_without_summary_advice() {
            openDisplayWitness("display-project");
            const error = displayTable("background", "coef");
            fitDisplayWitness();
            checkNoUncertainty(error(), "The fitted exact-zero coefficient still has an undetermined s.u.");
            const rows = Probe.rows(Session.project.fit.results);
            verify(rows.some(row => /iterations/i.test(row.metric)),
                   "The actual fit summary contains the completed fit metrics");
            const text = rows.map(row => row.metric + " " + row.value).concat(notDetermined()).join("\n");
            verify(notDetermined().length > 0, "The note about the missing uncertainty is there to be read");
            verify(!rankAdvice(text), "A full-rank fit gives no rank or fixing advice: " + text);
        }

        function test_exact_fit_without_tooltip_advice() {
            openDisplayWitness("display-project");
            const error = displayTable("background", "coef");
            fitDisplayWitness();
            checkNoUncertainty(error(), "The fitted exact-zero coefficient still has an undetermined s.u.");
            const reason = noUncertaintyMark(error()).reason;
            verify(!rankAdvice(reason),
                   "The actual uncertainty tooltip gives no rank or fixing advice: " + reason);
        }

        function checkPartialMoment() {
            const group = createTemporaryObject(momentPanel, surface,
                {structure: Session.project.currentStructure, options: Session.project.structureViewOptions});
            verify(group !== null && waitForPolish(group), "The fitted moment panel lays out");
            const selector = findChild(group, "atomSiteMoments.form");
            verify(selector !== null, "The production moment form selector is present");
            const errors = [];
            function check(label, actual, target, tolerance) {
                if (!actual || Math.abs(actual - target) > tolerance)
                    errors.push(label + " got " + actual + ", expected " + target);
            }
            function parse(cell) {
                if (!cell) return null;
                const m = cell.ToolTip.text.match(/s\.u\.\s*([0-9]+(?:\.[0-9]+)?)/i);
                return m ? Number(m[1]) : null;
            }
            const norm = Math.hypot(3 * .2, 4 * .3) / 5;
            const polar = Math.hypot(4 * .2, 3 * .3) / 25 * 180 / Math.PI;
            const checks = [
                [["atomSiteMoment.modulus.0", norm, .011]],
                [["atomSiteMoment.form.1.0", .2, .011], ["atomSiteMoment.form.2.0", .3, .011],
                 ["atomSiteMoment.formModulus.0", norm, .011]],
                [["atomSiteMoment.form.0.0", norm, .011], ["atomSiteMoment.form.1.0", polar, .12]]
            ];
            for (let index = 0; index < checks.length; ++index) {
                if (selector.currentIndex !== index)
                    selector.activated(index);
                tryCompare(selector, "currentIndex", index, 1000, "The actual moment form changes");
                verify(waitForPolish(group), "The selected moment form is laid out");
                for (const [id, value, tolerance] of checks[index])
                    check(selector.currentText + " " + id, parse(findChild(group, id)), value, tolerance);
                if (index === 0) {
                    for (const [id, expected] of [["my", .2], ["mz", .3]]) {
                        const cell = findChild(group, "atomSiteMoment." + id + ".0");
                        verify(cell && cell.item, "The crystal-axis parameter remains available");
                        const shown = String(cell.parameter.error).replace(/\s/g, "");
                        check(id + " s.u. text", shown ? Number(shown) : null, expected, .00001);
                    }
                }
            }
            compare(errors.length, 0,
                    "Independent output uncertainties match the propagated values: " + errors.join("; "));
        }

        function test_partial_moment_live() {
            openDisplayWitness("moment");
            fitDisplayWitness();
            checkMomentTooltip();
            Session.closeProject();
            openDisplayWitness("partial-fit");
            checkPartialMoment();
        }

        function test_partial_moment_reopened() {
            openDisplayWitness("partial-fit");
            Session.closeProject();
            openDisplayWitness("partial-fit");
            checkPartialMoment();
        }

        function selectedParameter(block, uid) {
            return Probe.rows(Session.project.parameters).map(row => row.parameter).find(parameter =>
                parameter.blockName === block && parameter.uid === uid);
        }

        function test_point_projection_fixed() {
            openDisplayWitness("fixed");
            tryCompare(Session.project, "currentDatasetIndex", 1, 1500,
                       "The app shows the declared second fitted point");
            const parameter = selectedParameter("structure", "cell.length_b");
            verify(parameter !== undefined, "The selected point exposes the fixed cell length");
            compare(parameter.value, 6, "The app reads the selected point's recorded fixed length");
            verify(!parameter.hasUncertainty,
                   "The app clears the template's prior uncertainty for the selected fixed input");
        }

        function test_point_projection_two_banks() {
            openDisplayWitness("two-banks");
            tryCompare(Session.project, "currentDatasetIndex", 0, 1500,
                       "The app shows the earlier measured multi-bank point");
            const parameters = Probe.rows(Session.project.parameters).map(row => row.parameter);
            const first = parameters.filter(p => p.blockName === "experiment" && p.uid === "background.coef");
            const second = parameters.filter(p => p.blockName === "other" && p.uid === "background.coef");
            compare(first.length, 2, "The selected first bank exposes both coefficients");
            compare(second.length, 2, "The selected second bank exposes both coefficients");
            verify(first.every(p => p.suUndefined),
                   "Only the first bank has the selected point's dropped-direction uncertainties");
            verify(Math.abs(first[0].value + first[1].value - 7) < 0.0002,
                   "The app shows the identifiable coefficient sum for the measured first bank");
            verify(second.every(p => p.hasUncertainty && p.uncertainty > 0),
                   "The independent second bank retains its finite fitted uncertainties");
            checkHeldAfterScan("experiment", true);
            checkHeldAfterScan("other", false);
        }

        function checkHeldAfterScan(block, undetermined) {
            const label = selectedParameter(block, "background.coef").rowLabel;
            const held = () => Probe.rows(Session.project.parameters).find(row =>
                row.blockName === block && row.rowLabel === label
                && row.parameter.uid === "background.coef");
            const fitted = held().parameter.value;
            held().parameter.free = false;
            tryVerify(() => !held().parameter.free && Session.project.readyForEdit()
                            && !Session.project.calculating, 5000,
                      "The coefficient is held without another scan");
            compare(Session.project.currentDatasetIndex, 0, "The earlier fitted point stays shown");
            compare(held().parameter.value, fitted, "Holding a coefficient keeps its fitted value");
            const error = displayTable("background", "coef", label, block);
            compare(noUncertaintyMark(error()).visible, undetermined,
                    "The held row says what this point's own fit gave in " + block);
            if (undetermined)
                checkNoUncertainty(error(), "The held row in " + block);
            compare(held().parameter.suUndefined, undetermined,
                    "The held item agrees with this point's own fit in " + block);
            compare(rankAdvice(held().parameter.suReason), undetermined,
                    "Only the coefficient that fit could not determine carries its advice");
        }

        function checkPointStart(folder, index, block, value, hasSeed) {
            openDisplayWitness(folder);
            tryCompare(Session.project, "currentDatasetIndex", index, 1500,
                       "Analysis shows the same saved point as the report");
            const parameter = selectedParameter(block, "background.coef");
            verify(parameter !== undefined, "Analysis exposes the first coefficient in this bank");
            compare(parameter.value, value, "The selected point retains its fitted coefficient");
            if (hasSeed) {
                compare(Number(parameter.startText.replace(/\s/g, "")), value,
                        "Analysis reads the matching bank's analytic background seed");
            } else {
                compare(parameter.startText, "", "The resumed point has no known start in Analysis");
            }
            compare(parameter.changeText, "", "Analysis leaves change blank for this coefficient");
        }

        function test_point_start_prior() {
            checkPointStart("start-prior", 1, "experiment", 6, true);
        }

        function test_point_start_bank() {
            checkPointStart("start-bank", 1, "other", 7, true);
        }

        function test_point_start_resume() {
            checkPointStart("start-resume", 0, "experiment", 5);
        }

        function parallelStarts(stage, banks) {
            const folder = "parallel-" + stage + "-" + banks;
            const index = stage === "first" ? 1 : 3;
            openDisplayWitness(folder);
            tryCompare(Session.project, "currentDatasetIndex", index, 2500,
                       "Analysis opens the same parallel scan point as the fitted report");
            if (stage === "refit") {
                const edited = selectedParameter("other", "background.coef");
                verify(edited !== undefined, "The refit has a free coefficient in the second bank");
                edited.value = 25;
                tryCompare(edited, "value", 25, 3000, "Analysis has an explicit new seed before refit");
            }
            if (stage === "refit" || stage === "own") {
                fitDisplayWitness();
                tryCompare(Session.project, "currentDatasetIndex", index, 2500,
                           "The refit publishes the same final point");
                tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project),
                          5000, "The refitted values are available in Analysis");
            }
            const blocks = stage === "refit" ? ["other"]
                         : (banks === "linked" ? ["experiment", "other"] : ["experiment"]);
            const rows = {};
            for (const block of blocks) {
                const parameter = selectedParameter(block, "background.coef");
                verify(parameter !== undefined, "The coefficient is present in the selected bank");
                rows[block] = {value: parameter.value, start: parameter.startText,
                               change: parameter.changeText, direction: parameter.changeDirection};
            }
            verify(SettingsProof.write(Probe.referenceUrl(folder), "shown-starts.json", JSON.stringify(rows)),
                   "The actual Analysis cells are captured for comparison with the report");
        }

        function test_parallel_start_first_single() { parallelStarts("first", "single"); }
        function test_parallel_start_first_linked() { parallelStarts("first", "linked"); }
        function test_parallel_start_later_single() { parallelStarts("later", "single"); }
        function test_parallel_start_later_linked() { parallelStarts("later", "linked"); }
        function test_parallel_start_own_linked() { parallelStarts("own", "linked"); }
        function test_parallel_start_refit_linked() { parallelStarts("refit", "linked"); }

        function endpoint(label) {
            return Probe.rows(Session.project.parameters).find(row =>
                row.blockName === "bank" && row.category === "background"
                && row.rowLabel === label && row.name === "intensity").parameter;
        }

        function checkEndpointMarks() {
            const held = endpoint("pA");
            const fitted = endpoint("pB");
            verify(held.free, "The held endpoint has been released for the next fit");
            compare(held.value, 7, "Analysis retains the authored held value");
            compare(fitted.value, 4, "Analysis retains the independently observed fitted endpoint");
            const fittedError = displayTable("background", "intensity", "pB");
            checkNoUncertainty(fittedError(),
                    "The genuine zero-s.u. fit keeps its mark in the Analysis row");
            verify(fitted.suUndefined, "The fitted item carries the zero-s.u. warning");
            const heldError = displayTable("background", "intensity", "pA");
            verify(!held.suUndefined, "The released item did not participate in this fit");
            verify(!noUncertaintyMark(heldError()).visible,
                   "The Analysis row leaves the Undo-only value unmarked");
        }

        function test_held_endpoint_live() {
            openDisplayWitness("held-endpoint");
            const held = endpoint("pA");
            held.free = false;
            verify(!held.free && held.hasUncertainty,
                   "The authored coefficient is fixed with an earlier uncertainty");
            fitDisplayWitness();
            endpoint("pA").free = true;
            checkEndpointMarks();
        }

        function test_held_endpoint_reopened() {
            openDisplayWitness("saved-endpoint");
            checkEndpointMarks();
        }

        function test_held_endpoint_scan() {
            openDisplayWitness("saved-endpoint");
            tryCompare(Session.project, "currentDatasetIndex", 0, 1500,
                       "The reopened scan shows its actual saved point");
            checkEndpointMarks();
        }

        function test_zero_scan_result() {
            openDisplayWitness("unfitted");
            let coefficient = selectedParameter("experiment", "background.coef");
            verify(coefficient.free, "The unfitted control is a free coefficient");
            verify(!coefficient.suUndefined, "A free unfitted coefficient has no uncertainty warning");
            Session.closeProject();

            openDisplayWitness("scan-zero");
            const error = displayTable("background", "coef");
            coefficient = selectedParameter("experiment", "background.coef");
            checkNoUncertainty(error(), "The fitted zero of the scan");
            const zero = [coefficient.startText, error().text, coefficient.changeText];
            verify(!rankAdvice(noUncertaintyMark(error()).reason), "The exact full-rank fit gives no rank advice");
            coefficient.value = 7;
            tryCompare(coefficient, "value", 7, 3000, "Analysis shows the pending edit");
            verify(!coefficient.suUndefined, "A pending edit has no fitted uncertainty");
            verify(SettingsProof.write(Probe.referenceUrl("scan-zero"), "shown-zero.json", JSON.stringify(zero)),
                   "Analysis captures the fitted zero s.u. alongside Start and Change");
        }

        function test_refused_linked_analysis() {
            for (const kind of ["template", "refused"]) {
                openDisplayWitness(kind);
                tryCompare(Session.project, "currentDatasetIndex", 1, 2000,
                           "Analysis selects the same measured point in the two projects");
                if (kind === "refused") {
                    tryVerify(() => Session.project.fit.scanFailed === 1,
                              3000, "The readable refused attempt still contributes to Failed");
                }
                for (const bank of ["experiment", "other"]) {
                    const coefficient = selectedParameter(bank, "background.coef");
                    verify(coefficient !== undefined, "Each bank exposes its template coefficient");
                    compare(coefficient.value, 4, "A refusal never projects a stale fitted bank value");
                    compare(coefficient.startText, "", "The refused point has no fitted Start");
                    compare(coefficient.changeText, "", "The refused point has no fitted Change");
                    verify(!coefficient.suUndefined && !rankAdvice(coefficient.suReason),
                           "A refusal has no fitted uncertainty or rank advice");
                }
                const patterns = Session.project.patternExport;
                const written = signalSpy.createObject(surface, {target: patterns, signalName: "saved"});
                verify(written !== null && written.valid, "The shown pattern save can be observed");
                patterns.saveShown(Probe.referenceUrl(kind + ".csv"));
                tryCompare(written, "count", 1, 3000, "The selected pattern is saved");
                written.destroy();
                Session.closeProject();
            }
        }

        function continueLegacyScan(banks) {
            openDisplayWitness("continue-" + banks);
            const fit = Session.project.fit;
            tryCompare(fit, "scanFitted", 1, 2500, "Continue opens a scan with one retained fit");
            compare(fit.scanTotal, 8, "The retained fit has seven files still to run");
            const unreadable = signalSpy.createObject(surface, {target: fit, signalName: "resultsUnreadable"});
            const run = signalSpy.createObject(surface, {target: fit, signalName: "runningChanged"});
            verify(unreadable.valid && run.valid, "The live fit exposes refusals and running state");
            let acceptedLive = false;
            const onFitted = () => { if (fit.running && fit.scanFitted > 1) acceptedLive = true; };
            fit.scanFittedChanged.connect(onFitted);
            Preferences.engineThreads = 1;
            verify(fit.available, "Continue is ready with the partial result loaded");
            fit.start();
            tryVerify(() => run.count >= 2 && !fit.running, 20000, "Continue runs and settles");
            compare(unreadable.count, 0, "The running index accepts the first row with added seed columns");
            compare(fit.outcome, "success", "Continue completes without stopping the worker");
            compare(fit.scanFitted, 8, "The app adopts all newly written rows");
            verify(acceptedLive, "Rows are adopted while the worker is still running");
            fit.scanFittedChanged.disconnect(onFitted);
            unreadable.destroy();
            run.destroy();
        }

        function test_continue_legacy_single() { continueLegacyScan("single"); }
        function test_continue_legacy_linked() { continueLegacyScan("linked"); }

        function scanCoefficientCells() {
            const slots = [
                ["phase", "cell.length_a", "shared"],
                ["zeta", "linked_structure.scale", "bank"],
                ["alpha", "linked_structure.scale", "otherBank"],
            ];
            const cells = {};
            for (const [block, uid, key] of slots) {
                const parameter = selectedParameter(block, uid);
                verify(parameter !== undefined, "Each selected structure or bank slot is present: " + block);
                cells[key] = {value: parameter.value, start: parameter.startText,
                              change: parameter.changeText, free: parameter.free,
                              undefinedSu: parameter.suUndefined,
                              advice: rankAdvice(parameter.suReason)};
            }
            return cells;
        }

        function test_reset_and_scan_edit_history() {
            openDisplayWitness("undo-scan");
            const project = Session.project;
            const root = Probe.referenceUrl("undo-scan");
            const files = ["analysis/results.csv", "analysis/results_experiments.csv"];
            const saved = files.map(file => SettingsProof.text(root, file));
            const index = project.currentDatasetIndex;
            compare(index, 1, "The project shows the selected second point");
            tryCompare(project.fit, "scanFitted", 2, 2500, "Both fitted points are available before Reset");
            const before = scanCoefficientCells();

            const otherCell = () => selectedParameter("phase", "cell.length_b");
            verify(otherCell() !== undefined && !otherCell().free, "The other cell length starts fixed");
            otherCell().free = true;
            tryVerify(() => project.readyForEdit() && !project.calculating && otherCell()?.free && project.canUndo,
                      5000, "Changing the other cell's Free flag creates an ordinary template edit");
            project.undo();
            tryVerify(() => project.readyForEdit() && !project.calculating && otherCell()?.free === false && project.canRedo,
                      5000, "Undo takes back the Free flag change");
            compare(project.currentDatasetIndex, index, "Undo keeps the selected point");
            const undone = scanCoefficientCells();
            compare(undone, before, "Undo rebuilds the selected point's fitted cells and Start");
            project.redo();
            tryVerify(() => project.readyForEdit() && !project.calculating && otherCell()?.free && project.canUndo,
                      5000, "Redo reapplies the Free flag change");
            compare(project.currentDatasetIndex, index, "Redo keeps the selected point");
            const redone = scanCoefficientCells();
            compare(redone, before, "Redo rebuilds the selected point's fitted cells and Start");
            compare(project.fit.scanFitted, 2, "Ordinary Undo and Redo keep both fitted points");
            compare(files.map(file => SettingsProof.text(root, file)), saved,
                    "Ordinary Undo and Redo leave both saved result files byte-for-byte unchanged");

            const question = signalSpy.createObject(surface, {target: project, signalName: "oneWayAsked"});
            verify(question !== null && question.valid, "The Reset confirmation can be observed");
            project.fit.reset();
            tryCompare(question, "count", 1, 2000, "Reset asks before removing the scan results");
            project.answerOneWay(question.signalArguments[0][0], true);
            question.destroy();
            tryCompare(project.fit, "scanFitted", 0, 5000, "Reset clears the fitted scan");
            // The cleared scan count can arrive before Analysis stops showing the saved point.
            const sharedCell = () => selectedParameter("phase", "cell.length_a");
            tryVerify(() => project.readyForEdit() && !project.calculating && Probe.datasetReady(project)
                         && sharedCell()?.startText === "",
                      5000, "Analysis has replaced the saved point with the cleared template");
            compare(project.currentDatasetIndex, index, "Reset preserves the selected point");
            const reset = scanCoefficientCells();
            verify(otherCell()?.free && project.canUndo, "Reset retains the older Free flag edit");
            project.undo();
            tryVerify(() => project.readyForEdit() && !project.calculating && otherCell()?.free === false && project.canRedo,
                      5000, "The next Undo takes back the Free flag and settles");
            compare(project.currentDatasetIndex, index, "Undo keeps the selected point after Reset");
            compare(project.fit.scanFitted, 0, "Undo leaves the scan results cleared");
            verify(!project.canUndo, "The remaining history has no step for Reset");
            const afterResetUndo = scanCoefficientCells();
            compare(afterResetUndo, reset, "Undo leaves the selected point on the cleared template");
            verify(SettingsProof.write(root, "undo-cells.json",
                                       JSON.stringify({before, undone, redone, reset, afterResetUndo})),
                   "Capture Analysis cells around ordinary Undo and Redo and around Reset");
        }

        function test_prepared_width_seed() {
            openDisplayWitness("prepared-width");
            const project = Session.project;
            tryCompare(project, "currentDatasetIndex", 1, 2000, "Select the second fitted point");
            const width = project.currentExperiment.peak.parameterNamed("broad_gauss_w");
            verify(width !== undefined && width.free, "The first bank has a free Gaussian width");
            width.value = 0;
            tryCompare(width, "value", 0, 3000, "The edited point enters a zero width before refit");
            fitDisplayWitness();
            tryVerify(() => !project.calculating && Probe.datasetReady(project),
                      5000, "The prepared width's fit is ready to display");
            compare(project.currentDatasetIndex, 1, "The refit returns to the edited terminal point");
            const fitted = project.currentExperiment.peak.parameterNamed("broad_gauss_w");
            verify(SettingsProof.write(Probe.referenceUrl("prepared-width"), "width-cells.json",
                                       JSON.stringify({value: fitted.value, start: fitted.startText,
                                                       change: fitted.changeText})),
                   "Capture the active bank's admitted start and displayed change");
        }

        function test_export_saved_fit() {
            openDisplayWitness("export");
            tryCompare(Session.project, "currentDatasetIndex", 1, 1500,
                       "The project opens on the second fitted dataset");
            const coefficient = selectedParameter("experiment", "background.coef");
            verify(coefficient !== undefined, "The selected dataset exposes its background");
            compare(coefficient.value, 6, "The initial Analysis value is the saved fit");
            coefficient.value = 25;
            tryCompare(coefficient, "value", 25, 3000, "The unfitted value is visible in Analysis");

            const patterns = Session.project.patternExport;
            const written = signalSpy.createObject(surface, {target: patterns, signalName: "saved"});
            verify(written !== null && written.valid, "The bulk export completion signal is available");
            patterns.saveAll(Probe.referenceUrl("all-patterns"));
            tryCompare(written, "count", 1, 10000, "All datasets finish exporting after the edit");
            written.destroy();
            const report = Session.project.report;
            report.writesHtml = true;
            report.writesPdf = false;
            report.writesCif = false;
            report.embedLibraries = false;
            const saved = signalSpy.createObject(surface, {target: report, signalName: "saved"});
            report.prepareSave();
            report.saveReport("sans-serif");
            tryCompare(saved, "count", 1, 10000, "The real HTML report saves after the edit");
            saved.destroy();
        }

        function test_parameter_table_names_undetermined_uncertainties() {
            const path = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/rank_deficiency/near"));
            verify(Session.openProject(path), "The analytic near-degenerate model opens");
            tryVerify(() => !Session.project.calculating && Probe.datasetReady(Session.project),
                      20000, "The initial pattern is ready before fitting");
            const group = parameters.createObject(surface, {project: Session.project});
            verify(group !== null && waitForPolish(group),
                   "The visible Analysis parameter group finishes layout");
            fitDisplayWitness();
            const table = Ui.find(group, "parameters.list", true);
            verify(table !== null, "The real Analysis parameter table is present");
            table.sourceModel.categoryFilter = "background";
            table.sourceModel.variability = ParameterFilterModel.All;
            for (let reason = 1; reason <= 4; ++reason)
                table.sourceModel.setShownGroup(reason, true);
            const rows = Probe.rows(table.sourceModel);
            compare(rows.filter(row => row.name === "coef").length, 2,
                    "The analytic model has exactly two coefficient rows");
            const indices = ["1", "2"].map(label => rows.findIndex(
                row => String(row.rowLabel) === label && row.name === "coef"));
            verify(indices.every(index => index >= 0),
                   "The table exposes both independently named coefficient rows");
            for (const index of indices) {
                table.positionViewAtIndex(index, ListView.Contain);
                tryVerify(() => table.itemAtIndex(index) !== null, 1000,
                          "The fitted coefficient row is instantiated");
                const error = Ui.find(table.itemAtIndex(index), "parameters.su." + index, true);
                verify(error !== null, "The real table row exposes its standard uncertainty");
                checkNoUncertainty(error, "The app marks the missing uncertainty instead of a finite error");
            }
        }
    }

    Component { id: signalSpy; SignalSpy {} }
}
