// SPDX-License-Identifier: BSD-3-Clause
import QtQuick
import QtTest
import "ExampleProjects.js" as Examples
import EasyApplication.Gui.Style as Style
import edi.app
import "UiInteraction.js" as Ui
import "RenderedTable.js" as Render

Item {
    id: surface
    width: 1100
    height: 900
    ListModel {
        id: supplied
        dynamicRoles: true
        property bool stale: false
        property string calculationError: ""
    }
    FontMetrics { id: glyphMetrics }
    Component {
        id: experimentGroup
        ExperimentsGroup {
            width: 950
            collapsed: false
        }
    }
    Component {
        id: measuredGroup
        MeasuredRangeGroup {
            width: 950
        }
    }
    Component {
        id: componentProjection
        Item {
            property var table: ({
                    componentNames: ["alpha", "beta", "gamma"]
                })
            property var row
            readonly property var values: ApplicationInfo.nativeListProjection(2)
        }
    }
    Component {
        id: recentGroup
        RecentProjectsGroup {
            width: 950
            collapsed: false
        }
    }
    TestCase {
        name: "TableStatusStates"
        when: windowShown
        function init() {
            failOnWarning(/.*/);
            Session.closeProject();
            supplied.clear();
            supplied.stale = false;
            supplied.calculationError = "";
            verify(Examples.fixture(Session, "pd-neut-cwl_cosio-d20"), "The independently named measured example opens");
        }
        function cleanup() {
            Session.closeProject();
        }
        function drawnIcon(cell, icon, colour) {
            const glyph = Style.Fonts.icon(icon).text;
            verify(glyph !== "", "The expected status icon resolves to a glyph");
            let ink;
            tryVerify(() => {
                ink = Render.texts(cell).find(item => item.text === glyph);
                return ink !== undefined;
            }, 2000, "The expected glyph is actually drawn in the row");
            tryVerify(() => Qt.colorEqual(ink.color, colour), 2000, "The glyph settles to the required colour");
            tryVerify(() => Render.glyphInk(ink, cell, glyphMetrics, glyph)?.paints,
                      2000, "The status glyph paints inside its cell");
        }
        function drawnRing(cell, colour) {
            const circle = Render.descendants(cell).find(item => item.visible && item.radius > 0 && item.border && item.border.width > 0);
            verify(circle !== undefined && circle.width > 0 && circle.height > 0, "The status draws a hollow circle");
            tryVerify(() => Qt.colorEqual(circle.border.color, colour), 2000, "The ring settles to the required colour");
            tryVerify(() => {
                const rect = circle.mapToItem(cell, 0, 0, circle.width, circle.height);
                const clip = Render.clippedBounds(circle, cell, rect);
                return clip.shown && circle.border.color.a > 0
                    && clip.right - clip.left >= circle.width - 0.6
                    && clip.bottom - clip.top >= circle.height - 0.6;
            }, 2000, "The whole status ring paints inside its cell");
        }
        function test_fit_outcomes_update_the_existing_cell() {
            supplied.append({
                experiment: Session.project.currentExperiment,
                name: "bank",
                fitOutcome: "",
                datasetCount: 3,
                bankCount: 0,
                banked: false,
                typeTags: null,
                datasetsTag: {label: "×3"},
                firstDataset: 0,
                fittedCount: 0,
                pendingData: ""
            });
            const group = createTemporaryObject(experimentGroup, surface, {
                project: Session.project
            });
            const table = Ui.find(group, "experiments.list");
            verify(table !== null, "The real Experiments table consumes the supplied fit states");
            table.sourceModel = supplied;
            verify(waitForPolish(table), "The fit status delegate completes actual layout");
            const cell = Ui.find(group, "experiments.fit.0");
            verify(cell !== null, "The experiment has a real Fitted cell");
            // ADR-0134: draw aggregate progress. Each completed outcome still has its own tooltip.
            const cases = [
                ["", 0, "empty", "Not fitted"],
                ["success", 3, "fitted", "Success"],
                ["maxIterations", 3, "fitted", "Max iterations"],
                ["noStep", 3, "fitted", "No step"],
                ["notConverged", 3, "fitted", "Not converged"],
                ["stopped", 3, "fitted", "Stopped"],
                ["superseded", 0, "empty", "Superseded"],
                ["skipped", 0, "empty", "Skipped"],
                ["failed", 0, "empty", "Failed"],
                ["refused", 0, "empty", "Refused"],
                ["success", 1, "partial", "1 of 3 datasets fitted"],
                ["success", 3, "fitted", "Success"]
            ];
            for (const [outcome, count, shape, word] of cases) {
                supplied.setProperty(0, "fitOutcome", outcome);
                supplied.setProperty(0, "fittedCount", count);
                verify(waitForPolish(table), "A changed outcome completes status layout");
                compare(Ui.find(group, "experiments.fit.0"), cell, "Fit transitions update the same live cell");
                compare(cell.toolTip, word, "The tooltip retains the outcome or the exact partial count");
                verify(!Render.texts(cell).some(item => item.text.toLowerCase().includes(word.toLowerCase())), "Outcome words stay in the tooltip");
                const colour = count ? Style.Colors.green : Style.Colors.themeForegroundDisabled;
                drawnRing(cell, colour);
                const visibleMark = () => Render.descendants(cell).find(item => item.visible && typeof item.shape === "string");
                if (shape === "empty") {
                    tryVerify(() => visibleMark() === undefined, 2000, "An unfitted experiment has no mark inside its ring");
                } else {
                    tryVerify(() => {
                        const canvas = visibleMark();
                        if (!canvas || !canvas.available || canvas.width <= 0 || canvas.height <= 0
                                || canvas.shape !== shape || !Qt.colorEqual(canvas.inkColor, colour))
                            return false;
                        const rect = canvas.mapToItem(cell, 0, 0, canvas.width, canvas.height);
                        const clip = Render.clippedBounds(canvas, cell, rect);
                        return clip.shown && canvas.inkColor.a > 0
                            && clip.right - clip.left >= canvas.width - 0.6
                            && clip.bottom - clip.top >= canvas.height - 0.6;
                    }, 2000, "Partial and full completion draw their own green circle marks");
                }
            }
            table.sourceModel = null;
        }
        function test_calculation_states_update_the_existing_cell() {
            tryVerify(() => Session.project !== null, 5000, "The requested asynchronous example becomes the active project");
            supplied.append({
                x: 12,
                intensityMeas: 8,
                intensityMeasSu: 2,
                intensityCalc: 7,
                dSpacing: 3.4,
                excluded: false,
                calcStatus: "incl"
            });
            const group = createTemporaryObject(measuredGroup, surface, {
                experiment: Session.project.currentExperiment
            });
            const table = Ui.find(group, "data.list");
            verify(table !== null, "The real measured-data table consumes the independent calculation input");
            table.sourceModel = supplied;
            verify(waitForPolish(table), "The measured status delegate completes actual layout");
            const delegate = table.itemAtIndex(0);
            const cells = Render.cells(delegate);
            const baseColumnCount = 9;
            const declaredPhaseCount = 1;
            compare(Session.project.structures.count, declaredPhaseCount, "The independently named input declares one structure");
            compare(table.componentNames.length, declaredPhaseCount, "Each declared structure has its appended component column");
            compare(cells.length, baseColumnCount + declaredPhaseCount, "The measured row retains all base columns and its declared structure component");
            const projection = createTemporaryObject(componentProjection, surface, {
                row: {
                    model: {
                        componentIntensities: [1.25, 9.5, 16.75]
                    }
                }
            });
            compare(projection.values, [1.25, 9.5, 16.75], "The native projection preserves the independent intensities in header order");
            projection.row = {
                model: {
                    componentIntensities: [1.25, 9.5]
                }
            };
            compare(projection.values.slice(0, 2), [1.25, 9.5], "A partial curve still displays the values for its first two headers");
            compare(projection.values.length, 3, "A partial curve retains the slot for every header");
            verify(Number.isNaN(projection.values[2]), "The missing third intensity holds an empty-cell sentinel");
            projection.row = {
                model: {}
            };
            compare(projection.values.length, 3, "An absent curve still holds all three column slots");
            verify(projection.values.every(value => Number.isNaN(value)), "Every unavailable intensity uses the empty-cell sentinel");
            compare(group.shown("pd_calc.component_intensities_net", NaN), "", "The actual measured-table display bridge renders the missing sentinel as blank");
            compare(group.shown("pd_calc.component_intensities_net", 1.375), "1.375", "The actual measured-table display bridge renders a nontrivial contribution");
            const cell = cells[8];
            const neutral = Style.Colors.themeForegroundMinor;
            const pending = [true, "", "incl", "pending", neutral, ""];
            const states = [
                pending,
                [false, "supplied calculation failure", "incl", "failed", Style.Colors.red, "ed:fit-failed-or-was-refused"],
                [false, "", "incl", "incl", Style.Colors.green, "ed:fit-converged"],
                [false, "", "excl", "excl", neutral, "ed:assistant-activity-hidden"],
                pending
            ];
            for (const [stale, error, key, word, colour, icon] of states) {
                supplied.stale = stale;
                supplied.calculationError = error;
                supplied.setProperty(0, "calcStatus", key);
                verify(waitForPolish(table), "A calculation-state transition completes actual layout");
                compare(Render.cells(table.itemAtIndex(0))[8], cell, "Pending, failed, included and excluded states update the same cell");
                compare(cell.icon, icon, "Calculation states give the specified mark");
                compare(cell.ring, icon === "", "Only pending calculation draws a ring");
                verify(Qt.colorEqual(cell.iconColor, colour), "The calculation state has its required colour");
                verify(String(cell.toolTip).toLowerCase().includes(word), "Calculation tooltips retain their corresponding state word");
                if (!icon)
                    drawnRing(cell, colour);
                else
                    drawnIcon(cell, icon, colour);
            }
        }
        function test_recent_availability_updates_the_existing_cell() {
            supplied.append({
                label: "supplied project",
                path: "/independent/project",
                inBrowser: false,
                available: true
            });
            const group = createTemporaryObject(recentGroup, surface);
            const table = Ui.find(group, "recentProjects.list");
            verify(table !== null, "The real Recent projects table consumes independent availability states");
            table.sourceModel = supplied;
            verify(waitForPolish(table), "The Recent projects delegate completes actual layout");
            const cell = Ui.find(group, "recentProjects.status.0");
            for (const available of [true, false, true]) {
                supplied.setProperty(0, "available", available);
                verify(waitForPolish(table), "Availability changes complete actual layout");
                compare(Ui.find(group, "recentProjects.status.0"), cell, "Availability changes update the existing Recent projects status cell");
                const icon = available ? "ed:fit-converged" : "ed:messages";
                const colour = available ? Style.Colors.green : Style.Colors.red;
                compare(cell.icon, icon, "Found and Missing use their distinct status marks");
                compare(cell.toolTip, available ? "Found" : "Missing", "Availability stays named in the tooltip");
                verify(Qt.colorEqual(cell.iconColor, colour), "Found is green and Missing is red");
                drawnIcon(cell, icon, colour);
            }
        }
    }
}
