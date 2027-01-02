// SPDX-License-Identifier: BSD-3-Clause
import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import "ExampleProjects.js" as FixedExamples
import QtQuick.Window
import QtQuick.Controls
import QtTest
import QtGraphs
import edi.app
import ReportAcceptance 1.0
import EdiAcceptance 1.0
import EasyApplication.Gui.Globals as Globals
import EasyApplication.Gui.Style as Style
import "ApprovedPalette.js" as Approved
import "RenderedTable.js" as Render
import "UiInteraction.js" as Ui
import "../../fixtures/scan_views/input.js" as Input
import "../../fixtures/scan_views/oklab.js" as Oklab

Rectangle {
    id: surface
    width: Math.min(1200, Screen.desktopAvailableWidth)
    height: Math.min(850, Screen.desktopAvailableHeight)
    color: "white"
    Component {
        id: factory
        ScanViewChart {
            width: Math.min(1100, surface.Window.window.width)
            height: Math.min(760, surface.Window.window.height)
            shown: false
        }
    }
    Component {
        id: patternReferenceFactory
        PatternChart {
            visible: false
            shown: false
            width: 800
            height: 500
        }
    }
    TestCase {
        id: test
        name: "ScanViewContent"
        when: windowShown
        property var chart
        property var reductionLayer
        property var projectLocation
        property var applicationWindow
        property var preferencesDialog
        property var preferencesSelector
        SignalSpy { id: askedOneWay; target: Session.project; signalName: "oneWayAsked" }
        SignalSpy { id: deferredScanSave; target: Session; signalName: "deferredSaveSettled" }
        SignalSpy { id: seriesLoadSettled; signalName: "dataLoadSettled" }
        SignalSpy { id: seriesRecalculated; signalName: "recalculated" }
        Component {
            id: preferencesFactory
            AppPreferencesDialog {}
        }
        property var samples: JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/viridis.json")).samples
        function test_private_copy_required() {
            for (const root of ["", "experiments", "file://relative", "https://example.invalid/project"])
                for (const generator of [Input.prepare, Input.joint, Input.dense, Input.edgeBanks, Input.gap, Input.coincident, Input.measuredTofMembership]) {
                    let writes = 0, refused = false;
                    const proof = {
                        write: () => {
                            ++writes;
                            return true;
                        }
                    };
                    try {
                        generator(proof, root);
                    } catch (error) {
                        refused = String(error).includes("nonempty absolute private project URL");
                    }
                    verify(refused, "Every scan fixture generator refuses an absent or relative private-copy URL before using it");
                    compare(writes, 0, "A failed private project copy cannot write fixture data into the caller's working tree");
                }
        }
        function logicalImage(item, image = grabImage(item)) {
            verify(image.width > 0 && image.height > 0 && item.width > 0 && item.height > 0, "The rendered observer requires a nonempty image and logical item");
            const sx = image.width / item.width, sy = image.height / item.height;
            return {
                width: item.width,
                height: item.height,
                pixelCentreX: x => (Math.floor((x + 0.5) * sx) + 0.5) / sx,
                pixel: (x, y) => image.pixel(Math.floor((x + 0.5) * sx), Math.floor((y + 0.5) * sy))
            };
        }
        function cleanup() {
            seriesRecalculated.target = null;
            if (reductionLayer)
                reductionLayer.destroy();
            reductionLayer = null;
            if (preferencesDialog) {
                preferencesDialog.close();
                if (!applicationWindow)
                    preferencesDialog.destroy();
            }
            preferencesDialog = null;
            preferencesSelector = null;
            // A case may open the application window beside a chart of its own: that chart goes too.
            if (chart && (!applicationWindow || chart.parent === surface))
                chart.destroy();
            if (applicationWindow) {
                applicationWindow.close();
                applicationWindow.destroy();
            }
            applicationWindow = null;
            chart = null;
            Session.closeProject();
        }
        function open(mode, kind = "bands") {
            Style.Colors.theme = Style.Colors.LightTheme;
            Preferences.resetToDefaults();
            Preferences.patternYScale = "linear";
            Preferences.chartHighlightSelected = false;
            if (typeof Preferences.scanMapColours === "string")
                Preferences.scanMapColours = "viridis";
            Preferences.colourScheme = "main";
            const location = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/scan_template/project"));
            projectLocation = location;
            Input.prepare(SettingsProof, location, mode === "stacked" && kind === "rows" ? "bounded-rows" : kind);
            verify(Session.openProject(location), "The scan actor opens a private real project with independent analytic datasets");
            compare(Session.project.experiments.count, 3, "Every analytic dataset appears in the real scan selector");
            Session.project.currentExperimentIndex = 1;
            chart = factory.createObject(surface, {
                project: Session.project,
                mode
            });
            verify(chart !== null, "The actor creates the production scan view, initially without reading");
            return Session.project.scanViews;
        }
        function ready(scan, normalMapDirection = true) {
            Preferences.chartHighlightSelected = false;
            chart.shown = true;
            tryCompare(scan, "loaded", scan.count, 8000, "Every listed dataset finishes its asynchronous read");
            surface.Window.window.update();
            verify(waitForPolish(chart) && waitForRendering(chart), "The actual scan drawing has a completed frame");
            if (chart.mode === "map" && normalMapDirection) {
                const direction = findChild(chart, "scanView.map.toolbar.direction");
                verify(direction !== null, "The Map exposes its direction selector");
                choose(direction, 1);
                compare(direction.currentText, "Normal", "Fixed-table pixel witnesses explicitly choose Normal rather than theme-dependent Auto");
            }
            const reverse = Render.descendants(chart).find(item => item.visible && typeof item.checked === "boolean" && /reverse/i.test(String(item.objectName) + " " + item.toolTip));
            if (reverse && reverse.checked) {
                mouseClick(reverse, reverse.width / 2, reverse.height / 2);
                tryCompare(reverse, "checked", false, 1000, "Each independent scan witness explicitly starts with forward colours");
                verify(waitForRendering(chart), "The forward palette setup reaches a completed frame");
            }
        }
        function exposeStack() {
            if (chart.mode === "stacked") {
                chart.zoomY = [-.05, 1.05];
                chart.Window.window.update();
                verify(waitForPolish(chart) && waitForRendering(chart), "The colour witness gives boundary Stacked lines clear space from the plot frame");
            }
        }
        function stackedAt(index, count, fraction) {
            const step = ["overlay", "close", "medium", "wide", "separate"].indexOf(Session.project.stackedSpacing);
            const share = step / 4;
            const height = 1 - share + share / count;
            const baseline = count > 1 ? index * (1 - height) / (count - 1) : 0;
            // ADR-0041 keeps half an em on both edges of the rendered plot.
            const margin = Style.Sizes.fontPixelSize / (2 * named("layer").height);
            return margin + (1 - 2 * margin) * (baseline + height * fraction);
        }
        function selectionLabel(index) {
            const axes = named("axes"), coordinate = chart.mode === "stacked" ? stackedAt(index, chart.scan.count, 0) : chart.scan.rowOf(index);
            if (coordinate < axes.axisY.min || coordinate > axes.axisY.max)
                return null;
            surface.Window.window.update();
            verify(waitForPolish(chart) && waitForRendering(chart), "The selected row label reaches its actual rendered layout");
            const selectedColour = chart.mode === "stacked" ? named("layer").colourOf(index) : Style.Colors.themeAccent;
            let label, text;
            tryVerify(() => {
                const matches = Render.descendants(chart).filter(item =>
                    item.objectName === "scanView." + chart.mode + ".rowLabel." + index &&
                    item.visible && item.opacity > 0);
                if (matches.length !== 1)
                    return false;
                label = matches[0];
                if (!label.segments.some(segment => segment.text && segment.bold === true) ||
                    String(label.textColor) !== String(selectedColour))
                    return false;
                text = Render.texts(label).find(item => item.font.family === Style.Fonts.ptSansBold.name &&
                    item.font.styleName === "Bold" && item.opacity > 0);
                return text !== undefined && Ui.rendered(text) && String(text.color) === String(selectedColour);
            }, 1500, "Exactly one drawn selected label settles to the real bold face and the correct dataset or accent colour");
            const root = Ui.windowRoot(chart.Window.window), at = text.mapToItem(root, 0, 0);
            const opacity = label.opacity;
            label.opacity = 0;
            chart.Window.window.update();
            verify(waitForRendering(chart), "The label ink reference captures the real underlay without its text");
            const underlay = logicalImage(root);
            label.opacity = opacity;
            chart.Window.window.update();
            verify(waitForRendering(chart), "The selected label is restored before its actual ink is compared");
            const frame = logicalImage(root);
            let drawn = false;
            for (let y = 0; y < text.height && !drawn; ++y)
                for (let x = 0; x < text.width && !drawn; ++x)
                    drawn = ink(frame.pixel(Math.floor(at.x + x), Math.floor(at.y + y)), selectedColour, underlay.pixel(Math.floor(at.x + x), Math.floor(at.y + y)));
            verify(drawn, "The selected label has actual dataset or Map accent ink inside its rendered text bounds");
            compare(findChild(chart, "scanView." + chart.mode + ".current"), null, "The retired selection rectangle is absent from the actual scan chart");
            return label;
        }
        function named(suffix) {
            const item = findChild(chart, "scanView." + chart.mode + "." + suffix);
            verify(item !== null, "The scan actor reaches its actual " + suffix + " item");
            return item;
        }
        function test_current_row_tracks_async_coordinates_data() {
            return [
                {
                    tag: "stacked",
                    mode: "stacked"
                },
                {
                    tag: "map",
                    mode: "map"
                }
            ];
        }
        function test_current_row_tracks_async_coordinates(data) {
            const scan = open(data.mode);
            compare(scan.loaded, 0, "The marker is observed before background reading starts");
            compare(scan.rowOf(1), 1, "The selected dataset begins at its independent file-index position");
            ready(scan);
            compare(Session.project.currentExperimentIndex, 1, "The selected dataset remains unchanged throughout asynchronous placement");
            compare(scan.rowOf(1), 250, "The second independent TEMP field becomes the scan coordinate");
            selectionLabel(1);
        }
        function test_unreadable_pattern_is_visibly_refused_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_unreadable_pattern_is_visibly_refused(data) {
            const scan = open(data.mode, "broken");
            ready(scan);
            verify(scan.error.length > 0, "The deliberately malformed pattern produces a real read refusal");
            const texts = Render.texts(chart).map(item => item.text).join(" ");
            verify(texts.includes("all594791.dat") && /error|fail|read|invalid|refus/i.test(texts), "Both real scan views visibly identify and explain the unreadable dataset");
        }
        function test_map_key_and_image_use_frozen_interior_samples() {
            const scan = open("map");
            Preferences.patternYScale = "linear";
            Preferences.chartHighlightSelected = false;
            ready(scan);
            const layer = named("layer"), image = logicalImage(chart);
            compare(scan.xMin, 10, "The analytic map reads its declared x minimum");
            fuzzyCompare(scan.xMax, 112.4, 1e-9, "The analytic map reads its declared x maximum");
            compare(layer.displayMin, 0, "The map normalization starts at the independent zero-intensity band");
            compare(layer.displayMax, 255, "The map normalization ends at the independent maximum-intensity band");
            verify(image.width > 300 && image.height > 100, "The colormap witness captures actual nonempty Map pixels");
            const bar = named("colourBar.colours");
            verify(bar !== undefined, "The quantitative colour key is a real drawn item beside the image");
            function pixel(item, x, y) {
                const point = item.mapToItem(chart, x, y);
                return image.pixel(Math.round(point.x), Math.round(point.y));
            }
            for (let i = 1; i < samples.length - 1; ++i) {
                const sample = samples[i];
                const expected = sample.rgb.map(value => Math.floor(value * 255 + 0.5));
                const imagePixel = pixel(layer, (i + 0.5) / 7 * layer.width, layer.height * 0.2);
                const keyPixel = pixel(bar, bar.width / 2, (1 - sample.index / 255) * (bar.height - 1));
                for (const [pixel, name] of [[imagePixel, "image"], [keyPixel, "key"]])
                    for (const [channel, index] of [["r", 0], ["g", 1], ["b", 2]])
                        verify(Math.abs(Math.round(pixel[channel] * 255) - expected[index]) <= 1, "The real " + name + " pixel equals the independently frozen viridis interior sample " + sample.index + " channel " + channel + "; actual=" + pixel + "; expected=" + expected);
            }
        }
        function test_map_interpolates_between_neighboring_patterns() {
            const scan = open("map", "rows");
            ready(scan);
            // Owner amendment 2026-10-22 replaces centre-to-centre interpolation.
            checkEdgePixels([25, 175, 475, 775], [0, 128, 255], [[10, 112.4], [10, 112.4], [10, 112.4]], [50], true);
        }

        function ink(pixel, expected, background = ({
                r: 1,
                g: 1,
                b: 1
            })) {
            const channels = ["r", "g", "b"];
            let lower = 0, upper = 1;
            for (const channel of channels) {
                const span = expected[channel] - background[channel];
                if (span === 0) {
                    if (Math.abs(pixel[channel] - background[channel]) > 1 / 255)
                        return false;
                    continue;
                }
                const a = (pixel[channel] - background[channel] - 1 / 255) / span;
                const b = (pixel[channel] - background[channel] + 1 / 255) / span;
                lower = Math.max(lower, Math.min(a, b));
                upper = Math.min(upper, Math.max(a, b));
            }
            return lower > 0 && lower <= upper && upper <= 1;
        }
        function test_antialiased_ink_observer() {
            for (const [scale, x, y] of [[1, 3, 2], [1.5, 5, 3], [2, 7, 5]]) {
                const image = logicalImage({
                    width: 8,
                    height: 6
                }, {
                    width: 8 * scale,
                    height: 6 * scale,
                    pixel: (px, py) => Qt.rgba(px / 255, py / 255, 0, 1)
                });
                compare(image.width, 8, "The capture exposes the logical width at each device scale");
                compare(image.height, 6, "The capture exposes the logical height at each device scale");
                compare(image.pixel(3, 2), Qt.rgba(x / 255, y / 255, 0, 1), "The observer samples the physical centre of a logical pixel at integral and fractional device scales");
            }
            const olive = {
                r: 189 / 255,
                g: 223 / 255,
                b: 38 / 255
            };
            verify(ink({
                r: 223 / 255,
                g: 238 / 255,
                b: 147 / 255
            }, olive), "The ink observer accepts a common half-coverage alpha with independent one-byte channel quantization");
            verify(!ink({
                r: 225 / 255,
                g: 238 / 255,
                b: 147 / 255
            }, olive), "The ink observer rejects channels outside a common alpha interval at the same one-byte bound");
            const blue = {
                r: 0,
                g: 0,
                b: 1
            };
            verify(ink({
                r: 0.5,
                g: 0.5,
                b: 1
            }, blue), "The independent observer admits half-coverage blue antialiasing over white");
            verify(!ink({
                r: 1,
                g: 1,
                b: 1
            }, blue), "The independent observer rejects an undrawn white pattern");
            verify(!ink({
                r: 1,
                g: 0,
                b: 0
            }, blue), "The independent observer rejects ink of an unrelated colour");
        }
        function stackedPaletteRows(dark) {
            // ADR-0084 reserves positions 2–4 for structures before assigning the third dataset.
            return ["main", "colour-blind-safe"].map((file, index) => {
                const rows = SettingsProof.repoText("data/palettes/" + file + ".tsv").trim().split("\n").slice(1).map(row => row.split("\t"));
                return {
                    id: index === 0 ? "main" : "colourBlindSafe",
                    label: index === 0 ? "Main" : "Colour-blind safe",
                    colours: [0, 1, 5].map(position => rows[position][dark ? 3 : 2])
                };
            });
        }
        function test_every_pattern_is_drawn_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_every_pattern_is_drawn(data) {
            const scan = open(data.mode, "rows");
            ready(scan);
            exposeStack();
            const layer = named("layer"), axes = named("axes");
            if (data.mode === "stacked") {
                tryVerify(() => axes.axisY.min === -0.05 && axes.axisY.max === 1.05
                          && layer.yMin === -0.05 && layer.yMax === 1.05
                          && layer.drawnDatasetCount === scan.count,
                          2000, "The padded Stacked range settles around all analytic patterns");
                chart.Window.window.update();
                verify(waitForRendering(chart), "The analytic Stacked lines render at the settled range before their pixels are sampled");
            }
            const colours = data.mode === "stacked" ? stackedPaletteRows(false)[0].colours : ["#440154", "#21918c", "#fde725"];
            for (let index = 0; index < 3; ++index) {
                if (data.mode === "map") {
                    Session.project.currentExperimentIndex = (index + 1) % 3;
                    verify(waitForRendering(chart), "The selected-row overlay moves away from each independent map-row sample");
                }
                const frame = logicalImage(chart);
                const coordinate = data.mode === "stacked" ? stackedAt(index, 3, [0, 128, 255][index] / 255) : [100, 250, 700][index];
                const py = (axes.axisY.max - coordinate) / (axes.axisY.max - axes.axisY.min) * layer.height;
                const at = layer.mapToItem(chart, layer.width * 0.4, py);
                let present = false;
                for (let dy = -2; dy <= 2; ++dy) {
                    const pixel = frame.pixel(Math.round(at.x), Math.round(at.y) + dy);
                    const expected = {
                        r: parseInt(colours[index].slice(1, 3), 16) / 255,
                        g: parseInt(colours[index].slice(3, 5), 16) / 255,
                        b: parseInt(colours[index].slice(5, 7), 16) / 255
                    };
                    present = present || ink(pixel, expected);
                }
                verify(present, "The actual " + data.mode + " view draws independently specified pattern " + index + " at its physical scan coordinate; expected=" + colours[index] + " actualColour=" + layer.colourOf(index));
            }
        }
        function test_scan_top_margin_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_scan_top_margin(data) {
            const scan = open(data.mode);
            ready(scan);
            const plot = named("layer").mapToItem(chart, 0, 0);
            verify(plot.y > 0, "The scan plot keeps a positive top margin for its labels");
            for (const text of Render.texts(chart)) {
                const point = text.mapToItem(chart, 0, 0);
                verify(point.y >= 0 && point.y + text.height <= chart.height + 0.5, "Every scan label, including the Map maximum, fits inside the view");
            }
        }
        function test_selected_map_label_is_always_drawn() {
            const scan = open("map");
            ready(scan);
            for (const index of [0, 2, 1]) {
                Session.project.currentExperimentIndex = index;
                verify(waitForRendering(chart), "The newly selected Map dataset reaches a completed real frame");
                selectionLabel(index);
            }
        }
        function axisControl(axis) {
            return named("toolbar." + ({x: "xaxis", y: "rows", z: "yscale"})[axis]);
        }
        function openPreferences() {
            if (!preferencesDialog)
                preferencesDialog = applicationWindow ? findChild(applicationWindow, "preferences") : preferencesFactory.createObject(surface);
            verify(preferencesDialog !== null, "The palette witness opens the actual application Preferences dialog");
            if (applicationWindow && !Preferences.dialogShown)
                Ui.click(test, Probe, applicationWindow, "appBar.button.preferences");
            else
                Preferences.dialogShown = true;
            tryCompare(preferencesDialog, "opened", true, 1000, "The actual Preferences dialog finishes opening before colour input");
            const tab = findChild(preferencesDialog.contentItem, "preferences.tab.appearance");
            verify(tab !== null && tab.enabled, "The actual Preferences Appearance tab is available");
            if (!tab.checked)
                mouseClick(tab, tab.width / 2, tab.height / 2);
            tryCompare(tab, "checked", true, 1000, "Actual input chooses the Preferences Appearance page");
            tryVerify(() => !Ui.moving(preferencesDialog.contentItem), 2000, "The actual Preferences page finishes moving before colour input");
            verify(waitForPolish(preferencesDialog.contentItem), "Preferences colour controls finish layout before input");
        }
        function preferenceColour(label) {
            openPreferences();
            const name = label === "Palette" ? "preferences.colours" : "preferences.mapColours";
            const box = findChild(preferencesDialog.contentItem, name);
            verify(box !== null && box.count > 1, "Preferences exposes the populated " + label + " selector");
            return box;
        }
        function paletteSelector(mode) {
            if (mode === "map")
                return named("toolbar.colourMap");
            preferencesSelector = preferenceColour("Palette");
            return preferencesSelector;
        }
        function settledFrame(item, requirement) {
            verify(waitForPolish(item), "The chart and its controls finish laying out");
            item.Window.window.update();
            verify(waitForRendering(item), requirement);
        }
        function scanHit(item) {
            const point = Ui.clickPoint(item);
            if (!point || !item.enabled || !item.Window.window)
                return null;
            const root = item.Window.window.contentItem;
            const hit = item.mapToItem(root, point.x, point.y);
            return hit.x >= 0 && hit.x < root.width && hit.y >= 0 && hit.y < root.height ? point : null;
        }
        function clickScanSelector(control, point, morePopup, toolbar) {
            const popup = control.popup, window = control.Window.window;
            const root = window.contentItem;
            function rect(item) {
                const bounds = item.mapToItem(root, Qt.rect(0, 0, item.width, item.height));
                return [bounds.x, bounds.y, bounds.width, bounds.height];
            }
            function state() {
                const hit = control.mapToItem(root, point.x, point.y);
                return {
                    point: [hit.x, hit.y],
                    targetRect: rect(control),
                    enabled: control.enabled,
                    visible: control.visible,
                    windowActive: window.active,
                    applicationActive: Qt.application.state === Qt.ApplicationActive,
                    moreRect: morePopup ? rect(morePopup.contentItem) : null,
                    moreOpened: morePopup ? morePopup.opened : null,
                    moreVisible: morePopup ? morePopup.visible : null,
                    moreMoving: morePopup ? Ui.moving(morePopup.contentItem) : null,
                    selectorVisible: popup.visible
                };
            }
            const pressed = [], watches = [];
            const items = [...Render.descendants(toolbar), ...Render.descendants(morePopup?.contentItem)];
            for (const item of items) {
                if (!item.visible || typeof item.pressed !== "boolean" || typeof item.pressedChanged !== "function")
                    continue;
                const record = () => {
                    if (item.pressed)
                        pressed.push(item);
                };
                item.pressedChanged.connect(record);
                watches.push([item, record]);
            }
            let showed = false;
            const showing = () => { showed = true; };
            popup.aboutToShow.connect(showing);
            const before = state();
            let events;
            try {
                events = SettingsProof.selectorPointerEvents(control, () => mouseClick(control, point.x, point.y));
            } finally {
                popup.aboutToShow.disconnect(showing);
                for (const [item, record] of watches)
                    if (item)
                        item.pressedChanged.disconnect(record);
            }
            const receipt = {
                before, after: state(), events: Array.from(events), showed,
                pressed: pressed.map(item => ({
                    name: item?.objectName, type: String(item), selector: item === control
                }))
            };
            tryCompare(popup, "opened", true, 2000,
                       "Real input opens the requested scan selector: " + control.objectName +
                       "; press receipt " + JSON.stringify(receipt));
        }
        function choose(control, index) {
            if (control === preferencesSelector)
                openPreferences();
            settledFrame(chart, "The actual chart toolbar is drawn before choosing a control");
            const original = control;
            let morePopup = null;
            if (control.x < -1000) {
                const row = control.parent, more = findChild(row, row.objectName + ".more");
                let point;
                tryVerify(() => (point = scanHit(more)) !== null, 2000, "The active scan toolbar exposes More before input");
                mouseClick(more, point.x, point.y);
                morePopup = findChild(row, row.objectName + ".more.popup");
                verify(morePopup !== null, "The scan selector's More entrance owns its popup");
                tryCompare(morePopup, "opened", true, 2000, "Real pointer input opens the scan selector's overflow popup");
                settledFrame(morePopup.contentItem, "The open More popup is drawn before choosing a control");
                tryVerify(() => {
                    control = Render.descendants(morePopup.contentItem).find(item => item.objectName === original.objectName + ".overflow" && scanHit(item));
                    return control !== undefined && !Ui.moving(morePopup.contentItem);
                }, 2000, "The settled More popup exposes the requested live scan selector");
            }
            Ui.scrollIntoView(control);
            let point;
            tryVerify(() => (point = scanHit(control)) !== null, 2000,
                      "The scan selector finishes its transition in the active input viewport: " + control.objectName);
            const popup = control.popup;
            clickScanSelector(control, point, morePopup, original.parent);
            const list = popup.contentItem;
            list.positionViewAtIndex(index, ListView.Contain);
            let option;
            tryVerify(() => {
                option = list.itemAtIndex(index);
                point = scanHit(option);
                return point !== null && !list.moving;
            }, 2000, "The live scan selector exposes the settled requested option: " + control.textAt(index));
            mouseClick(option, point.x, point.y);
            tryCompare(popup, "visible", false, 2000, "The real selection popup closes before another scan input");
            tryCompare(original, "currentIndex", index, 2000, "Pointer input commits the requested scan axis or palette to the toolbar");
            if (morePopup)
                dismissScanMore(morePopup, chart.Window.window.contentItem);
            if (original === preferencesSelector) {
                verify(SettingsProof.key(control, Qt.Key_Escape), "Actual Escape input closes Preferences after the colour choice");
                tryCompare(preferencesDialog, "visible", false, 2000, "The Preferences overlay closes before observing actual scan pixels");
            }
            chart.Window.window.update();
            verify(waitForRendering(chart), "The selected scan setting reaches an actual frame");
        }
        function dismissScanMore(popup, root) {
            if (popup.visible) {
                const x = Math.floor(root.width / 2), y = Math.floor(root.height) - 2;
                const background = popup.background;
                const point = background.mapFromItem(root, x, y);
                verify(!background.contains(point), "The dismissal click is outside the More popup");
                mouseClick(root, x, y);
            }
            tryCompare(popup, "visible", false, 2000, "Outside pointer input dismisses More before observing the changed scan pixels");
        }
        function clickScanToggle(control, checked) {
            if (control.checked === checked)
                return;
            const original = control;
            const root = control.Window.window.contentItem;
            settledFrame(root, "The toolbar is drawn before the toggle is pressed");
            const toolbar = control.parent;
            let popup = null;
            if (toolbar.overflow && toolbar.overflow.includes(original)) {
                const more = findChild(toolbar, toolbar.objectName + ".more");
                let point;
                tryVerify(() => (point = scanHit(more)) !== null, 2000, "The visible More button can be pressed");
                mouseClick(more, point.x, point.y);
                popup = findChild(toolbar, toolbar.objectName + ".more.popup");
                verify(popup !== null, "More has its actual popup");
                tryCompare(popup, "opened", true, 2000, "The actual More popup opens for the requested toggle");
                settledFrame(popup.contentItem, "The overflow controls finish drawing");
                tryVerify(() => {
                    control = findChild(popup.contentItem, original.objectName + ".overflow");
                    return control && scanHit(control);
                }, 2000, "The live overflow copy of the requested toggle is clickable");
            }
            let point;
            tryVerify(() => (point = scanHit(control)) !== null, 2000, "The actual toggle has a clickable position");
            mouseClick(control, point.x, point.y);
            tryCompare(original, "checked", checked, 1000, "Clicking the actual toolbar toggle publishes the requested state");
            if (popup)
                dismissScanMore(popup, root);
        }
        function plotDigest() {
            const layer = named("layer"), frame = logicalImage(chart), colours = [];
            for (let x = 1; x < 16; ++x)
                for (let y = 1; y < Math.floor(layer.height); ++y) {
                    const at = layer.mapToItem(chart, layer.width * x / 16, y);
                    colours.push(String(frame.pixel(Math.round(at.x), Math.round(at.y))));
                }
            return colours.join(",");
        }
        function test_independent_axis_type_buttons_data() {
            const rows = [];
            for (const mode of ["stacked", "map"])
                for (const axis of ["x", "y", "z"])
                    rows.push({
                        tag: mode + "-" + axis,
                        mode,
                        axis
                    });
            return rows;
        }
        function test_independent_axis_type_buttons(data) {
            const scan = open(data.mode);
            ready(scan);
            const control = axisControl(data.axis), original = control.currentIndex;
            verify(control.count > 1, "The independent extraction fixture offers a genuine alternate axis choice");
            if (data.mode === "stacked" && data.axis === "y") {
                const layer = named("layer"), axes = named("axes");
                const colours = stackedPaletteRows(false)[0].colours.map(rgb);
                function checkRanks(order) {
                    for (let row = 0; row < colours.length; ++row)
                        fuzzyCompare(layer.rowOf(row), stackedAt(row, colours.length, 0), 1e-9,
                                     "Stacked keeps each dataset at its rank baseline in " + order + " order");
                    // The row labels can change the plot margins and pixel rounding.
                    tryVerify(() => {
                        const frame = logicalImage(chart);
                        return colours.every((colour, row) => [[1, 32], [3, 96], [5, 192]].every(([band, intensity]) => {
                            const value = stackedAt(row, colours.length, intensity / 255);
                            const x = layer.width * (band + 0.5) / 7;
                            const y = layer.height * (axes.axisY.max - value) / (axes.axisY.max - axes.axisY.min);
                            const at = layer.mapToItem(chart, x, y);
                            return [-2, -1, 0, 1, 2].some(dy => ink(frame.pixel(Math.round(at.x), Math.round(at.y) + dy), colour));
                        }));
                    }, 1000, "Every Stacked trace crosses the three independent band coordinates in " + order + " order");
                }
                compare(original, 0, "The Stacked chart starts in scientific row order");
                checkRanks("scientific");
                choose(control, 1);
                checkRanks("file");
                const files = ["all594687.dat", "all594791.dat", "all594842.dat"];
                compare(Array.from(files, (_, index) => scan.rowText(index)), files,
                        "The Stacked row order uses the independent filenames for all datasets");
                tryVerify(() => labelFor(rowLabels(), files[Session.project.currentExperimentIndex]).length === 1,
                          2000, "Stacked renders the selected dataset's filename after the row-order click");
                compare(Session.project.evolution.xMode, 1, "The same row-order input selects file index in Evolution");
                choose(control, original);
                checkRanks("restored scientific");
                compare(Session.project.evolution.xMode, 0, "Restoring scientific order restores the extracted axis in Evolution");
                return;
            }
            const mapZ = data.mode === "map" && data.axis === "z";
            function capture() {
                if (mapZ) {
                    mouseMove(surface, 2, 2);
                    tryCompare(named("pointer"), "containsMouse", false, 3000,
                        "The Map Z capture parks the pointer outside the plot");
                    tryCompare(named("hover"), "visible", false, 3000,
                        "No hover tooltip remains in the Map Z capture");
                    chart.Window.window.update();
                    verify(waitForRendering(chart), "The Map renders after the pointer leaves");
                }
                return plotDigest();
            }
            const before = capture();
            const beforeMap = mapZ ? grabImage(named("layer")) : null;
            function compareDrawing(phase, same, message) {
                try {
                    tryVerify(() => (capture() === before) === same, 1000, message);
                } catch (error) {
                    const folder = mapZ ? Probe.referenceUrl("") : null;
                    // A direct runner defaults to the checked-in reference fixtures.
                    if (folder && folder.toString() !== Probe.repoUrl("tests/fixtures/e04_t1/reference").toString()) {
                        const pointer = named("pointer"), tip = named("hover");
                        const state = {
                            phase, inside: pointer.containsMouse, dataset: tip.dataset,
                            visible: tip.visible, intensity: named("hover.intensity").text,
                            name: named("hover.name").segments.map(segment => segment.text || "").join("")
                        };
                        const path = file => SettingsProof.localPath(Probe.referenceUrl(file));
                        beforeMap.save(path("map-z-before.png"));
                        grabImage(named("layer")).save(path("map-z-" + phase + ".png"));
                        SettingsProof.write(folder, "map-z-" + phase + "-hover.json", JSON.stringify(state));
                        console.info("Map Z evidence", folder, JSON.stringify(state));
                    }
                    throw error;
                }
            }
            choose(control, (original + 1) % control.count);
            compareDrawing("changed", false, "Changing the " + data.axis + " type changes actual scan plot pixels, beyond the button's label; selector=" + control.objectName + " originalIndex=" + original + " expectedIndex=" + ((original + 1) % control.count) + " readIndex=" + control.currentIndex + " displayText=" + control.displayText);
            choose(control, original);
            compareDrawing("restored", true, "Restoring the axis type restores the same actual analytic scan drawing");
        }
        function test_zoom_stays_on_and_reset_restores_axes_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_zoom_stays_on_and_reset_restores_axes(data) {
            const scan = open(data.mode);
            ready(scan);
            const axes = named("axes"), pointer = named("pointer");
            const ranges = () => [axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max];
            const full = ranges();
            const drag = () => mouseDrag(pointer, pointer.width * 0.2, pointer.height * 0.2, pointer.width * 0.5, pointer.height * 0.5, Qt.LeftButton);
            for (const reset of [
                () => mouseClick(pointer, pointer.width * .45, pointer.height * .45, Qt.RightButton),
                () => clickReset()
            ]) {
                drag();
                tryVerify(() => axes.axisX.max - axes.axisX.min < full[1] - full[0] && axes.axisY.max - axes.axisY.min < full[3] - full[2], 1000, "Real box input zooms both scan axes, including after a reset");
                reset();
                tryVerify(() => ranges().every((value, index) => Math.abs(value - full[index]) <= Math.max(1, Math.abs(full[index])) * 1e-9), 1000, "Each real reset action restores both complete analytic scan ranges");
            }

            function clickReset() {
                const reset = named("toolbar.reset");
                const point = Ui.clickPoint(reset);
                verify(reset.enabled && point !== null, "The Home reset is exposed for real input after zooming");
                mouseClick(reset, point.x, point.y);
            }
        }
        function test_background_to_experiment_ramp_data() {
            return [
                {
                    tag: "map-light",
                    mode: "map",
                    dark: false
                },
                {
                    tag: "map-dark",
                    mode: "map",
                    dark: true
                }
            ];
        }
        function test_background_to_experiment_ramp(data) {
            const scan = open("map", "bands");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            const choices = chart.mapChoices, selector = paletteSelector("map");
            const roster = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/offered.json")).maps;
            compare(Array.from(choices), roster, "Map offers the approved six maps, replacing the former five figure-palette ramps");
            const preferences = preferenceColour("Map");
            compare(Array.from({
                length: preferences.count
            }, (_, index) => preferences.textAt(index)), Array.from({
                length: selector.count
            }, (_, index) => selector.textAt(index)), "Preferences and the Map toolbar show the same complete ordered map list");
            keyClick(Qt.Key_Escape);
            tryCompare(preferencesDialog, "visible", false, 1000, "Actual Escape closes the Preferences observer before Map input");
            choose(selector, 0);
            const expected = data.dark ? ["#181818", "#FC4F81"] : ["#FFFFFF", "#C8323C"];
            const layer = named("layer"), frame = logicalImage(chart);
            for (const index of [0, 1]) {
                const point = layer.mapToItem(chart, layer.width * (index ? 6.5 : .5) / 7, layer.height * .2);
                compare(String(frame.pixel(Math.round(point.x), Math.round(point.y))).toLowerCase(), expected[index].toLowerCase(), "Blue-Red retains both independently approved endpoint pixels in either theme");
            }
        }

        function test_stacked_schemes_and_line_width_data() {
            return [
                {
                    tag: "light",
                    dark: false
                },
                {
                    tag: "dark",
                    dark: true
                }
            ];
        }
        function test_stacked_schemes_and_line_width(data) {
            const scan = open("stacked", "rows");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            exposeStack();
            const schemes = stackedPaletteRows(data.dark);
            const selector = paletteSelector("stacked");
            compare(Array.from({length: selector.count}, (_, index) => selector.textAt(index)), schemes.map(scheme => scheme.label), "The shared Palette offers exactly the two ADR-0084 choices");
            const pattern = createTemporaryObject(patternReferenceFactory, surface, {
                experiment: Session.project.currentExperiment
            });
            verify(pattern !== null, "The Stacked width witness reaches the prior Pattern chart's actual measured series");
            const measured = Render.series(pattern).find(item => item.objectName === "chart.series.meas");
            verify(measured !== undefined, "The width comparison observes an actual Pattern measured line");
            compare(measured.width, 2, "The Pattern measured-line width is the owner's independently declared two logical pixels");
            for (const [index, scheme] of schemes.entries()) {
                choose(selector, index);
                tryCompare(chart, "stackedPalette", scheme.id, 1000, "The actual Stacked plot follows the shared Palette choice");
                const layer = named("layer"), axes = named("axes"), frame = logicalImage(chart);
                const colours = scheme.colours;
                for (let row = 0; row < 3; ++row) {
                    const coordinate = stackedAt(row, 3, [0, 128, 255][row] / 255);
                    const py = Math.round((axes.axisY.max - coordinate) / (axes.axisY.max - axes.axisY.min) * layer.height), px = Math.round(layer.width * .4), expected = rgb(colours[row]);
                    let coverage = 0;
                    for (let dy = -6; dy <= 6; ++dy) {
                        const at = layer.mapToItem(chart, px, py + dy), pixel = frame.pixel(Math.round(at.x), Math.round(at.y));
                        const bg = chart.colors.chartBackground;
                        const channel = ["r", "g", "b"].sort((a, b) => Math.abs(expected[b] - bg[b]) - Math.abs(expected[a] - bg[a]))[0];
                        const alpha = (pixel[channel] - bg[channel]) / (expected[channel] - bg[channel]);
                        verify(["r", "g", "b"].every(c => Math.abs(pixel[c] - (bg[c] + alpha * (expected[c] - bg[c]))) <= 3 / 255), "Every width sample is a composite of the independent scheme colour over the plot background");
                        coverage += Math.max(0, Math.min(1, alpha));
                    }
                    verify(Math.abs(coverage - 1.5 * .75) <= .15 * 1.5, "Every widely separated Stacked row has drawable independent scheme ink at the approved 1.5 pixel width and 75 percent opacity, including the selected dataset; coverage=" + coverage + " scheme=" + scheme.id + " row=" + row + " expectedWidth=" + (1.5 * .75) + " sampledBand=" + JSON.stringify({
                        x: px,
                        yMin: py - 6,
                        yMax: py + 6,
                        coordinate: coordinate,
                        rowValue: [100, 250, 700][row],
                        level: [0, 128, 255][row],
                        patternHeight: layer.patternHeight,
                        domain: [axes.axisY.min, axes.axisY.max],
                        layerSize: [layer.width, layer.height]
                    }) + " expectedColour=" + expected + " pixels=" + JSON.stringify(Array.from({
                        length: 13
                    }, (_, i) => ({
                                x: px,
                                y: py + i - 6,
                                colour: String(frame.pixel(Math.round(layer.mapToItem(chart, px, py + i - 6).x), Math.round(layer.mapToItem(chart, px, py + i - 6).y)))
                            }))));
                }
            }
        }
        function test_offered_maps_are_readable_in_both_themes_data() {
            const rows = [];
            const count = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/offered.json")).maps.length;
            for (const mode of ["stacked", "map"])
                for (const dark of [false, true])
                    for (let first = 0; first < count; first += 7)
                        rows.push({
                            tag: mode + (dark ? "-dark" : "-light") + "-part" + Math.floor(first / 7),
                            mode,
                            dark,
                            first,
                            last: Math.min(first + 7, count),
                            count
                        });
            return rows;
        }
        function test_offered_maps_are_readable_in_both_themes(data) {
            const scan = open(data.mode, data.mode === "stacked" ? "rows" : "bands");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            exposeStack();
            const references = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json"));
            const selector = paletteSelector(data.mode);
            const schemes = stackedPaletteRows(data.dark);
            const choices = data.mode === "map" ? Array.from(chart.mapChoices) : schemes.map(scheme => scheme.id);
            if (data.mode === "stacked")
                compare(Array.from({length: selector.count}, (_, index) => selector.textAt(index)), schemes.map(scheme => scheme.label), "Stacked uses the complete ADR-0084 Palette selector");
            else
                compare(choices, JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/offered.json")).maps, "Map retains the complete independently approved map inventory");
            for (const [index, name] of choices.entries()) {
                if (data.mode === "map") {
                    const reference = name === "blue-red" ? {
                        license: "BSD-3-Clause",
                        source: "Approved design, 2026-10-27"
                    } : references[name];
                    verify(reference !== undefined && reference.license && reference.source, "Every offered Map colour map has an independent published source and bundling licence: " + name);
                }
                if (index < data.first || index >= data.last)
                    continue;
                choose(selector, index);
                const layer = named("layer"), axes = named("axes");
                if (data.mode === "map") {
                    const frame = logicalImage(chart);
                    for (const [band, place] of [[1, 32], [3, 96], [5, 192]]) {
                        const point = layer.mapToItem(chart, layer.width * (band + 0.5) / 7, layer.height * 0.2);
                        const pixel = frame.pixel(Math.round(point.x), Math.round(point.y));
                        const expected = mapSample(name, place, data.dark, references);
                        for (const [channel, offset] of [["r", 1], ["g", 3], ["b", 5]])
                            verify(Math.abs(Math.round(pixel[channel] * 255) - parseInt(expected.slice(offset, offset + 2), 16)) <= 1, "The actual Map retains a published interior intensity colour in both themes: " + name);
                    }
                } else {
                    tryCompare(chart, "stackedPalette", name, 1000, "The actual Stacked plot follows the selected shared palette");
                    for (let row = 0; row < 3; ++row) {
                        Session.project.currentExperimentIndex = (row + 1) % 3;
                        surface.Window.window.update();
                        verify(waitForRendering(chart), "The dataset choice settles before observing each published Stacked curve colour");
                        const frame = logicalImage(chart);
                        const coordinate = stackedAt(row, 3, [0, 128, 255][row] / 255);
                        const py = (axes.axisY.max - coordinate) / (axes.axisY.max - axes.axisY.min) * layer.height;
                        const point = layer.mapToItem(chart, layer.width * 0.4, py);
                        const colour = schemes[index].colours[row];
                        const expected = rgb(colour), bg = chart.colors.chartBackground;
                        let present = false;
                        for (let dy = -2; dy <= 2; ++dy)
                            present = present || ink(frame.pixel(Math.round(point.x), Math.round(point.y) + dy), expected, bg);
                        verify(present, "Each Stacked pattern has the approved palette ink at its physical position in both themes: " + name + " row=" + row + " expected=" + colour + " background=" + bg + " samples=" + JSON.stringify([-2, -1, 0, 1, 2].map(dy => String(frame.pixel(Math.round(point.x), Math.round(point.y) + dy)))));
                    }
                }
                verify(chart.colors.chartLabels !== chart.colors.chartBackground, "The scan axis and key labels remain visible against the theme background");
            }
            compare(choices.length, data.mode === "map" ? data.count : 2, "Separate scan actors cover the complete map or palette inventory");
        }
        function mapSample(name, place, dark, references) {
            if (name !== "blue-red")
                return references[name].colours[place];
            const stops = dark ? ["#181818", "#6AA6EA", "#FC4F81"] : ["#FFFFFF", "#3F7FBF", "#C8323C"];
            const t = 2 * place / 255;
            return t <= 1 ? Oklab.gradient(stops[0], stops[1], t) : Oklab.gradient(stops[1], stops[2], t - 1);
        }
        function test_map_reverse_and_key_data() {
            const cases = [];
            const count = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/offered.json")).maps.length;
            for (const reverse of [false, true])
                for (const dark of [false, true])
                    cases.push({
                        tag: (reverse ? "reversed" : "forward") + (dark ? "-dark" : "-light") + "-part0",
                        reverse,
                        dark,
                        count
                    });
            return cases;
        }
        function test_map_reverse_and_key(data) {
            const scan = open("map");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            const direction = findChild(chart, "scanView.map.toolbar.direction");
            compare(Array.from({
                length: direction.count
            }, (_, i) => direction.textAt(i)), ["Auto", "Normal", "Inverted"], "The real selector exposes all three approved direction choices in order");
            const choices = chart.mapChoices;
            const roster = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/offered.json")).maps;
            compare(Array.from(choices), roster, "Direction actors retain exactly the approved six-map roster");
            const reference = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json"));
            const selector = findChild(chart, "scanView.map.toolbar.colourMap");
            const layer = named("layer"), bar = named("colourBar.colours");
            verify(bar !== undefined, "The direction witness reaches the actual quantitative colour key");
            for (const requested of [data.reverse ? 1 : 2, 0, data.reverse ? 2 : 1]) {
                choose(direction, requested);
                for (let choice = 0; choice < choices.length; ++choice) {
                    const name = choices[choice];
                    choose(selector, choice);
                    const first = mapSample(name, 0, data.dark, reference), last = mapSample(name, 255, data.dark, reference);
                    const bg = data.dark ? "#000000" : "#ffffff";
                    const distance = colour => [1, 3, 5].reduce((sum, at) => sum + Math.pow(parseInt(colour.slice(at, at + 2), 16) - parseInt(bg.slice(at, at + 2), 16), 2), 0);
                    const inverted = requested === 2 || (requested === 0 && distance(last) < distance(first));
                    const frame = logicalImage(chart);
                    for (const [band, index] of [[1, 32], [3, 96], [5, 192]]) {
                        const expected = mapSample(name, inverted ? 255 - index : index, data.dark, reference);
                        for (const [item, x, y] of [[layer, layer.width * (band + 0.5) / 7, layer.height * 0.2], [bar, bar.width / 2, (bar.height - 1) * (1 - index / 255)]]) {
                            const at = item.mapToItem(chart, x, y), pixel = frame.pixel(Math.round(at.x), Math.round(at.y));
                            for (const [channel, offset] of [["r", 1], ["g", 3], ["b", 5]])
                                verify(Math.abs(Math.round(pixel[channel] * 255) - parseInt(expected.slice(offset, offset + 2), 16)) <= 1, "Auto, Normal and Inverted image and key retain independent interior colours: " + name);
                        }
                    }
                }
            }
            const saved = data.reverse ? "inverted" : "normal";
            compare(Session.project.mapDirection, saved, "The project stores the selected direction name");
            Ui.saveProject(this, Session, "The direction choice saves through the actual project path");
            chart.destroy();
            chart = null;
            Session.closeProject();
            verify(Session.openProject(projectLocation), "A fresh project restores the direction choice");
            compare(Session.project.mapDirection, saved, "Reopening restores the direction name rather than the resolved Boolean");
        }
        function interpolationToggle(root) {
            return Render.descendants(root).find(item => typeof item.checked === "boolean" && /smooth|stepp|interpol/i.test(String(item.objectName) + " " + item.toolTip));
        }
        function mapStrip() {
            const layer = named("layer"), axes = named("axes");
            verify(waitForRendering(chart), "Map interpolation samples exclude only the unrelated selection overlay");
            const frame = logicalImage(chart), strip = [];
            for (let py = 2; py < layer.height - 2; ++py) {
                const at = layer.mapToItem(chart, layer.width * 0.4, py);
                const value = axes.axisY.max - py / layer.height * (axes.axisY.max - axes.axisY.min);
                strip.push({
                    pixel: frame.pixel(Math.round(at.x), Math.round(at.y)),
                    value,
                    py
                });
            }
            return strip;
        }
        function smoothStrip(strip) {
            return new Set(strip.map(row => String(row.pixel))).size > 3;
        }
        // Closed-form owner oracle: band boundaries are neighbour midpoints;
        // each blend extends one quarter of each adjacent band's own height.
        function edgeValue(y, x, bounds, levels, supports, smooth) {
            let own = -1;
            for (let i = 0; i < levels.length; ++i)
                if (y >= bounds[i] && y <= bounds[i + 1]) {
                    own = i;
                    break;
                }
            if (own < 0 || x < supports[own][0] || x > supports[own][1])
                return NaN;
            if (smooth)
                for (let i = 0; i < levels.length - 1; ++i) {
                    const lower = bounds[i + 1] - (bounds[i + 1] - bounds[i]) / 4;
                    const upper = bounds[i + 1] + (bounds[i + 2] - bounds[i + 1]) / 4;
                    if (y >= lower && y <= upper && x >= supports[i][0] && x <= supports[i][1] && x >= supports[i + 1][0] && x <= supports[i + 1][1])
                        return levels[i] + (levels[i + 1] - levels[i]) * (y - lower) / (upper - lower);
                }
            return levels[own];
        }
        function checkEdgePixels(bounds, levels, supports, columns, smooth) {
            verify(waitForRendering(chart), "The independent band-colour observation has a completed frame without its selection overlay");
            const layer = named("layer"), axes = named("axes"), frame = logicalImage(chart);
            const table = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json")).viridis.colours;
            const dy = (axes.axisY.max - axes.axisY.min) / layer.height;
            for (let row = 0; row < levels.length; ++row)
                for (const fraction of [.1, .2, .4, .6, .8, .9])
                    for (const x of columns) {
                        const y = bounds[row] + fraction * (bounds[row + 1] - bounds[row]);
                        if (y <= axes.axisY.min + dy * 2 || y >= axes.axisY.max - dy * 2)
                            continue;
                        const point = layer.mapToItem(chart, (x - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width, (axes.axisY.max - y) / dy);
                        const pixel = frame.pixel(Math.round(point.x), Math.round(point.y));
                        const value = edgeValue(y, x, bounds, levels, supports, smooth);
                        if (!Number.isFinite(value)) {
                            compare(String(pixel), chart.colors.isDarkPalette ? "#000000" : "#ffffff", "A dataset's unsupported column stays empty through its whole band in both modes; row=" + row + " fraction=" + fraction + " x=" + x);
                        } else {
                            // At most two logical pixels of raster sampling uncertainty, never a data tolerance.
                            const candidates = [-2, -1, 0, 1, 2].map(delta => edgeValue(y + delta * dy, x, bounds, levels, supports, smooth)).filter(Number.isFinite).map(v => rgb(table[Math.max(0, Math.min(255, Math.round(v)))]));
                            verify(candidates.some(c => ["r", "g", "b"].every(k => Math.abs(c[k] - pixel[k]) <= 2 / 255)), "Map pixels retain their own dataset except inside the quarter-band edge zone; row=" + row + " fraction=" + fraction + " x=" + x + " smooth=" + smooth + " actual=" + pixel + " analytic intensity=" + value);
                        }
                    }
        }
        function test_map_edge_bands_data() {
            const rows = [];
            for (const kind of ["value", "file", "datablock"])
                for (const smooth of [false, true])
                    for (const dark of [false, true])
                        rows.push({
                            tag: kind + "-" + (smooth ? "smooth" : "stepped") + "-" + (dark ? "dark" : "light"),
                            kind,
                            smooth,
                            dark
                        });
            return rows;
        }
        function test_map_edge_bands(data) {
            let scan;
            if (data.kind === "datablock") {
                Preferences.resetToDefaults();
                Preferences.scanMapColours = "viridis";
                const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project"));
                Input.edgeBanks(SettingsProof, root);
                verify(Session.openProject(root), "The edge-blend witness opens independently written unequal-support datablocks");
                chart = factory.createObject(surface, {
                    project: Session.project,
                    mode: "map"
                });
                scan = Session.project.scanViews;
            } else
                scan = open("map", "edges");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            const rows = axisControl("y");
            if (data.kind === "file")
                choose(rows, 1);
            const toggle = interpolationToggle(chart);
            verify(toggle !== undefined && toggle.enabled && toggle.visible, "Every row kind exposes the enabled hard-edge/edge-blend control");
            compare(toggle.checked, true, "Every row kind begins with the remembered default edge blending");
            clickScanToggle(toggle, data.smooth);
            settledFrame(chart, "The selected edge mode reaches the actual Map pixels");
            const bounds = data.kind === "value" ? [25, 175, 475, 775] : data.kind === "file" ? [-.5, .5, 1.5, 2.5] : [-.5, .5, 1.5];
            checkEdgePixels(bounds, data.kind === "datablock" ? [0, 255] : [0, 128, 255], data.kind === "datablock" ? [[10000, 50000], [30000, 90000]] : [[10, 50], [30, 90], [20, 80]], data.kind === "datablock" ? [40000, 20000, 70000] : [40, 20, 85], data.smooth);
        }
        function test_map_centre_crossing_data() {
            const rows = [];
            for (const near of [true, false])
                for (const smooth of [false, true])
                    for (const dark of [false, true])
                        rows.push({
                            tag: (near ? "near" : "far") + (smooth ? "-smooth" : "-stepped") + (dark ? "-dark" : "-light"),
                            near,
                            smooth,
                            dark
                        });
            return rows;
        }
        function test_map_centre_crossing(data) {
            const coordinates = data.near ? [100, 110, 1000] : [100, 990, 1000];
            const scan = open("map", data.near ? "uneven-near" : "uneven-far");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            compare([scan.rowOf(0), scan.rowOf(1), scan.rowOf(2)], coordinates, "The unequal-band witness uses the independently specified row coordinates");
            const toggle = interpolationToggle(chart);
            if (toggle.checked !== data.smooth)
                mouseClick(toggle, toggle.width / 2, toggle.height / 2);
            const bounds = data.near ? [95, 105, 555, 1005] : [-345, 545, 995, 1005];
            // Only datasets visible after zoom set the range (ADR-0102 rule 6).
            const [low, high] = data.near ? [1, 128] : [128, 255];
            tryCompare(named("layer"), "displayMin", data.near ? 0 : 1, 2000, "With every dataset in view the lowest of all sets the Map's floor");
            tryCompare(named("layer"), "displayMax", 255, 2000, "With every dataset in view the highest of all sets the Map's ceiling");
            chart.setZoom([30, 60], data.near ? [95, 235] : [860, 1005]);
            const layer = named("layer"), axes = named("axes");
            tryVerify(() => axes.axisX.min === 30 && axes.axisX.max === 60 &&
                axes.axisY.min === chart.zoomY[0] && axes.axisY.max === chart.zoomY[1], 2000,
                "The unequal Map bands are read after the axes reach their requested zoom");
            tryCompare(layer, "displayMin", low, 2000, "Only the visible datasets set the Map's floor");
            tryCompare(layer, "displayMax", high, 2000, "Only the visible datasets set the Map's ceiling");
            surface.Window.window.update();
            verify(waitForRendering(chart), "The highly uneven Map draws its zoomed edge without selection ink");
            const frame = logicalImage(chart);
            const dy = (axes.axisY.max - axes.axisY.min) / layer.height;
            const colours = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json")).viridis.colours;
            const witnesses = data.near ? [100, 103, 107, 109, 110, 111, 130, 170, 210, 217.5, 225] : [870, 882.5, 900, 950, 989, 990, 991, 993, 997, 1000];
            for (const y of witnesses) {
                const point = layer.mapToItem(chart, layer.width / 2, (axes.axisY.max - y) / dy);
                const actual = frame.pixel(Math.round(point.x), Math.round(point.y));
                const candidates = [-2, -1, 0, 1, 2].map(offset => edgeValue(y + offset * dy, 45, bounds, [1, 128, 255], [[10, 112.4], [10, 112.4], [10, 112.4]], data.smooth)).map(value => rgb(colours[Math.max(0, Math.min(255, Math.round(255 * (value - low) / (high - low))))]));
                verify(candidates.some(value => ["r", "g", "b"].every(channel => Math.abs(value[channel] - actual[channel]) <= 2 / 255)), "Actual Map blending follows edge-zone ownership through the middle row centre to its quarter-band endpoint; y=" + y + " smooth=" + data.smooth + " actual=" + actual);
            }
        }
        function test_map_intensity_labels_data() {
            const cases = [];
            for (const scale of ["linear", "sqrt", "log"])
                for (const range of ["large", "plain"])
                    for (const dark of [false, true])
                        cases.push({
                            tag: scale + "-" + range + (dark ? "-dark" : "-light"),
                            scale,
                            range,
                            dark
                        });
            return cases;
        }
        function test_map_intensity_labels(data) {
            const low = data.range === "large" ? 437233 : 1;
            const high = data.range === "large" ? 9853782 : 437233;
            // ADR-0041 §5: two significant digits, a power of ten only where it is shorter.
            const expected = data.range === "large" ? ["440000", "9900000"] : ["1", "440000"];
            const root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/scan_template/project"));
            for (const [index, file] of ["all594687.dat", "all594791.dat", "all594842.dat"].entries()) {
                const text = "XYDATA independent intensity endpoints\nTEMP " + [100, 250, 700][index] + "\n10 " + low + " 1\n40 " + high + " 1\n80 " + low + " 1\n";
                verify(SettingsProof.write(root, "experiments/d20_scan/" + file, text), "The label fixture writes its declared original-count endpoints");
            }
            Preferences.resetToDefaults();
            Preferences.patternYScale = data.scale;
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            verify(Session.openProject(root), "The intensity-label actor opens the independent scan");
            const component = Qt.createComponent(Qt.resolvedUrl("../../../app/qml/Components/ScanViewChart.qml"));
            compare(component.status, Component.Ready, "The label actor loads the actual production scan QML: " + component.errorString());
            chart = component.createObject(surface, {
                project: Session.project,
                mode: "map",
                shown: false,
                width: Math.min(1100, surface.Window.window.width),
                height: Math.min(760, surface.Window.window.height)
            });
            verify(chart !== null, "The actual scan chart is created with the native production model");
            ready(Session.project.scanViews);
            const layer = named("layer");
            const scale = data.scale === "log" ? PatternChartController.Log10 : data.scale === "sqrt" ? PatternChartController.Sqrt : PatternChartController.Linear;
            const reference = patternReferenceFactory.createObject(surface);
            verify(reference !== null, "The formatter comparison reaches the actual Pattern chart");
            const axis = Qt.createQmlObject('import QtGraphs; ValueAxis {}', surface);
            axis.min = layer.displayMin;
            axis.max = layer.displayMax;
            axis.tickAnchor = layer.displayMin;
            axis.tickInterval = layer.displayMax - layer.displayMin;
            const values = reference.yValues(axis, scale);
            compare(values.length, 2, "The Pattern reference has exactly the same two intensity ticks as the colour bar");
            fuzzyCompare(values[0], low, Math.abs(low) * 1e-10, "The lower rendered endpoint is the fixture's original count, including inverse scale conversion");
            fuzzyCompare(values[1], high, high * 1e-10, "The upper rendered endpoint is the fixture's original count, including inverse scale conversion");
            reference.destroy();
            axis.destroy();
            const mismatches = [];
            for (const width of [480, 1100]) {
                chart.width = width;
                verify(waitForPolish(chart) && waitForRendering(chart), "Each narrow and wide Map layout has a completed rendered frame");
                for (const [index, end] of ["min", "max"].entries()) {
                    const label = named("colourBar." + end);
                    verify(label.visible && label.text.length > 0 && label.width > 0 && label.height > 0, "Both intensity endpoints have actual visible text");
                    if (label.text !== expected[index])
                        mismatches.push(end + " at " + width + ": " + label.text + " instead of " + expected[index]);
                    const at = label.mapToItem(chart, 0, 0);
                    verify(at.x >= 0 && at.y >= 0 && at.x + label.width <= chart.width && at.y + label.height <= chart.height, "Each complete colour-bar label remains inside the chart at both widths and themes");
                    verify(label.contentWidth <= label.width + 0.5, "The colour-bar text is fully laid out inside its label without truncation");
                }
            }
            compare(mismatches, [], "ADR-0041: the colour-bar ends show the original counts with two significant digits");
        }
        function test_map_default_and_saved_choice() {
            const location = Globals.Vars.settingsFile;
            SettingsProof.erase(location, "ScanViews", "mapColours");
            compare(SettingsProof.settingFacts(location, "ScanViews", "mapColours").type, "invalid", "The default witness removes the actual saved Map choice before a fresh engine reads it");
            const code = 'import QtQuick; import edi.app; QtObject { property string preference:Preferences.scanMapColours }';
            const fresh = SettingsProof.restart(code);
            verify(!fresh.error, "The absent-choice witness starts a fresh production Map engine");
            compare(fresh.preference, "blue-red", "The absent Map preference uses the approved Blue-Red default");
            const scan = open("map");
            Preferences.scanMapColours = fresh.preference;
            ready(scan);
            compare(chart.mapChoices[paletteSelector("map").currentIndex], "blue-red", "The actual Map selector displays the independently reloaded absent-key default");
            const selector = paletteSelector("map"), choice = chart.mapChoices.indexOf("inferno");
            verify(choice >= 0, "A distinct published colour map provides the saved-choice witness");
            choose(selector, choice);
            tryCompare(Preferences, "scanMapColours", "inferno", 1000, "Real Map selector input updates the saved choice");
            tryVerify(() => SettingsProof.value(location, "ScanViews", "mapColours") === "inferno", 2000, "The selected Map choice reaches the actual settings file before restart");
            const saved = SettingsProof.restart(code);
            verify(!saved.error, "The saved-choice witness starts another fresh production engine");
            compare(saved.preference, "inferno", "The remembered Map preference remains bound to its toolbar selector");
        }
        function test_map_interpolation_default() {
            Preferences.resetToDefaults();
            const scan = open("map", "rows");
            ready(scan, false);
            verify(interpolationToggle(chart) !== undefined, "The Map toolbar exposes its actual stepped/smooth toggle");
            verify(smoothStrip(mapStrip()), "A new profile defaults to smooth blending across the analytic band edges");
        }
        function test_map_interpolation_toggle_data() {
            const rows = [];
            for (const smooth of [false, true])
                for (const dark of [false, true])
                    rows.push({
                        tag: (smooth ? "smooth" : "stepped") + (dark ? "-dark" : "-light"),
                        smooth,
                        dark
                    });
            return rows;
        }
        function test_map_interpolation_toggle(data) {
            const scan = open("map", "rows");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            const toggle = interpolationToggle(chart);
            verify(toggle !== undefined && toggle.visible && toggle.enabled, "A real Map toolbar toggle chooses stepped or smooth colour");
            if (smoothStrip(mapStrip()) !== data.smooth) {
                mouseClick(toggle, toggle.width / 2, toggle.height / 2);
                surface.Window.window.update();
                verify(waitForRendering(chart), "The actual interpolation toggle reaches a completed Map frame");
            }
            const strip = mapStrip(), background = String(chart.colors.chartBackground);
            compare(smoothStrip(strip), data.smooth, "Real input selects the requested interpolation rather than only changing its icon");
            verify(strip.length > 20 && strip.every(row => String(row.pixel) !== background), "Neither interpolation mode exposes background seams between any neighboring datasets");
            const table = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json")).viridis.colours;
            checkEdgePixels([25, 175, 475, 775], [0, 128, 255], [[10, 112.4], [10, 112.4], [10, 112.4]], [50], data.smooth);
            const checked = toggle.checked;
            tryVerify(() => SettingsProof.value(Globals.Vars.settingsFile, "ScanViews", "mapSmooth") === checked, 2000, "The real edge-mode preference reaches its settings file before the fresh-engine memory check");
            const fresh = SettingsProof.restart('import QtQuick; import edi.app; QtObject { property bool saved:Preferences.scanMapSmooth }');
            verify(!fresh.error, "A fresh production engine reloads the interpolation setting exercised by the actual control");
            compare(fresh.saved, checked, "Both actual stepped and smooth choices are remembered in a fresh engine");
        }
        function test_scan_toolbar_and_top_margin_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_scan_toolbar_and_top_margin(data) {
            const units = ["hover", "legend", "structureCurves", "reset"].map((name, index) => ({width: 40, group: index < 3 ? "display" : "navigation", name: "chart.toolbar." + name, movable: true}));
            for (const [room, count] of [[50, 1], [90, 1], [130, 3], [150, 3], [160, 4]]) {
                const packed = ToolbarRow.layout(units, 0, room, 0, 0, 10);
                compare(packed.shown.filter(Boolean).length, count, "Toolbar packing refills available room before reserving More, respecting the three-button group");
                verify(packed.shown.slice(0, 3).filter(Boolean).length !== 1, "A three-button group never leaves a lone member in the toolbar");
                compare(packed.more, count !== 4, "More appears exactly while a control remains outside the toolbar");
            }
            const axes = ["a", "b", "c", "reset"].map((name, index) => ({width: 40, group: index < 3 ? "viewAlong" : "navigation", name: "structure.toolbar." + name, movable: true}));
            for (const room of [50, 90, 130, 150, 160]) {
                const packed = ToolbarRow.layout(axes, 0, room, 0, 0, 10);
                const shownAxes = packed.shown.slice(0, 3).filter(Boolean).length;
                verify(shownAxes === 0 || shownAxes === 3, "Structure view-along a, b and c move to More together and return together");
                compare(packed.shown[3], true, "The higher-priority reset remains available while the axis unit moves to More");
                compare(shownAxes, room < 160 ? 0 : 3, "The complete axis unit returns exactly when it fits beside reset");
                compare(packed.more, room < 160, "The axis unit leaves More only when all controls fit");
            }
            const scan = open(data.mode);
            ready(scan);
            const controls = Render.descendants(chart).filter(item => item.visible && typeof item.count === "number" && typeof item.currentIndex === "number" && typeof item.textAt === "function");
            const toolbarColour = controls.filter(item => /palette|colourMap/.test(item.objectName));
            compare(toolbarColour.length, data.mode === "map" ? 1 : 0, "Only the Map retains a toolbar colour selector after colour choices move to Preferences");
            const layer = named("layer"), plot = layer.mapToItem(chart, 0, 0), axis = axisControl("x"), at = axis.mapToItem(chart, 0, 0);
            verify(at.y >= 0 && at.y + axis.height <= plot.y && at.y > 0, "The scan toolbar keeps its actual axis line and positive plot margin after palette relocation");
            for (const text of Render.texts(chart)) {
                const point = text.mapToItem(chart, 0, 0);
                verify(point.y >= 0 && point.y + text.height <= chart.height + .5, "Every scan axis and key label stays inside the chart after palette relocation");
            }
            const before = grabImage(layer), palette = paletteSelector(data.mode), previous = palette.currentIndex;
            choose(palette, (previous + 1) % palette.count);
            verify(!before.equals(grabImage(layer)), "Real colour-choice input in Preferences or the Map shortcut changes actual scan pixels");
        }

        function test_owner_axis_name_data() {
            return ["pattern", "stacked", "map"].map(mode => ({
                        tag: mode,
                        mode
                    }));
        }
        function test_owner_axis_name(data) {
            const scan = open(data.mode === "pattern" ? "stacked" : data.mode);
            ready(scan);
            if (data.mode === "pattern") {
                chart.destroy();
                chart = patternReferenceFactory.createObject(surface, {
                    experiment: Session.project.currentExperiment,
                    shown: true,
                    visible: true
                });
            }
            const selector = data.mode === "pattern" ? findChild(chart, "chart.toolbar.xaxis") : axisControl("x");
            verify(selector !== null, "Each actual chart exposes its x selector before caption input");
            tryVerify(() => selector.enabled, 8000, "Calculated data make the real d-spacing entry selectable");
            let dSeen = false;
            for (let index = 0; index < selector.count; ++index) {
                choose(selector, index);
                const entry = selector.textAt(index);
                if (/^(x:\s*)?d(?:-spacing)?$/.test(entry)) {
                    dSeen = true;
                    compare(selector.displayText, "x: d-spacing", "The selected d-axis caption is the owner's full quantity name on every chart");
                    compare(entry, "x: d-spacing", "The d-axis list entry uses the same full x: d-spacing caption as its selection");
                } else
                    compare(selector.displayText.replace(/^x:\s*/, ""), entry.replace(/^x:\s*/, ""), "Every other opened x-axis entry and selected quantity retain the same name");
            }
            verify(dSeen && selector.count > 1, "The name witness exercises both native and d quantities");
        }
        function test_owner_d_availability_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_owner_d_availability(data) {
            const scan = open(data.mode);
            chart.project = null;
            const selector = axisControl("x");
            compare(selector.currentIndex, 0, "A view with no calculated dataset names its native axis");
            verify(!selector.enabled, "Without calculated data the actual d selector cannot be operated");
            mouseClick(selector, selector.width / 2, selector.height / 2);
            compare(selector.currentIndex, 0, "Actual input cannot select d before a dataset calculation exists");
            chart.project = Session.project;
            ready(scan);
            tryVerify(() => selector.enabled, 8000, "The first real nonzero-wavelength calculation makes d selectable without recreating the chart");
            choose(selector, 1);
            const axes = named("axes");
            // The chart uses the core point column, whose CW angle is raw (ADR-0041).
            const expected = [10, 112.4].map(x => 1.87 / (2 * Math.sin(x * Math.PI / 360))).sort((a, b) => a - b);
            tryVerify(() => Math.abs(axes.axisX.min - expected[0]) < 1e-5 && Math.abs(axes.axisX.max - expected[1]) < 1e-5, 2000, "Selecting newly available d uses the declared raw-angle Bragg point column at both nontrivial domain ends" + "; expected=" + JSON.stringify(expected) + " observedAtPollStart=" + JSON.stringify([axes.axisX.min, axes.axisX.max]) + " selector=" + selector.displayText + " nativeEndpoints=[10,112.4] wavelength=1.87 zero=0.29 convention=raw-angle");
        }
        function test_owner_toolbar_centred_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_owner_toolbar_centred(data) {
            const scan = open(data.mode);
            ready(scan);
            chart.width = 640;
            verify(waitForPolish(chart) && waitForRendering(chart), "The narrow chart lays out its actual toolbar and More button");
            const toolbar = findChild(chart, "scanView." + data.mode + ".toolbar");
            verify(toolbar !== null, "The actual narrow chart exposes its toolbar");
            const controls = toolbar.units.map(unit => unit.item).filter(item => item.visible);
            verify(controls.some(item => item.objectName === toolbar.objectName + ".reset"),
                "The actual narrow toolbar still exposes the reset control");
            const overflow = Array.from(toolbar.overflow);
            const more = findChild(toolbar, toolbar.objectName + ".more");
            verify(more !== null, "The live toolbar owns its More action");
            compare(more.visible, overflow.length > 0, "More is shown exactly when the controls leave the row");
            const tools = controls.filter(item => !overflow.includes(item));
            if (more.visible)
                tools.push(more);
            verify(tools.length > 1, "The row has multiple drawn controls");
            for (const item of tools) {
                const at = item.mapToItem(chart, 0, 0, item.width, item.height);
                verify(Ui.exposed(item) && fullyExposed(item) && at.x >= 0 && at.y >= 0 &&
                    at.x + at.width <= chart.width + 1 && at.y + at.height <= chart.height + 1,
                    "Every row control including More is wholly inside the chart: " + item.objectName);
            }
            const left = Math.min(...tools.map(item => item.mapToItem(chart, 0, 0).x));
            const right = Math.max(...tools.map(item => item.mapToItem(chart, item.width, 0).x));
            // The selector row ends one unit from the right edge and starts two from the left (ADR-0017).
            const unit = Style.Sizes.fontPixelSize;
            const layer = named("layer"), centre = (2 * unit + chart.width - unit) / 2;
            verify(Math.abs((left + right) / 2 - centre) <= 1, "The drawn toolbar controls share the dataset selector row's horizontal centre" + "; expectedSelectorCentre=" + centre + " readLineCentre=" + ((left + right) / 2) + " readExtents=" + JSON.stringify([left, right]) + " plot=" + JSON.stringify({
                left: layer.mapToItem(chart, 0, 0).x,
                width: layer.width
            }) + " tools=" + JSON.stringify(tools.map(item => ({
                        name: item.objectName,
                        left: item.mapToItem(chart, 0, 0).x,
                        right: item.mapToItem(chart, item.width, 0).x
                    }))));
        }
        function test_owner_secondary_click_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_owner_secondary_click(data) {
            const scan = open(data.mode);
            ready(scan);
            const pointer = named("pointer"), axes = named("axes");
            const full = [axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max];
            mouseDrag(pointer, pointer.width * .2, pointer.height * .2, pointer.width * .6, pointer.height * .6, Qt.LeftButton);
            tryVerify(() => axes.axisX.max - axes.axisX.min < full[1] - full[0], 1000, "Actual drag creates a non-default scan zoom before resetting it");
            mouseClick(pointer, pointer.width * .45, pointer.height * .45, Qt.RightButton);
            tryVerify(() => [axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max].every((x, i) => Math.abs(x - full[i]) < 1e-9), 1000, "An actual secondary click restores both full scan axis ranges");
        }
        function test_owner_zoom_samples_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_owner_zoom_samples(data) {
            const scan = open(data.mode, "zoom");
            ready(scan);
            Session.project.currentExperimentIndex = 0;
            const pointer = named("pointer"), axes = named("axes"), layer = named("layer");
            const values = [0, 17, 230, 41, 180, 64, 255, 11];
            function zoom(left, right) {
                const xmin = axes.axisX.min, xmax = axes.axisX.max;
                const start = (left - xmin) / (xmax - xmin) * pointer.width;
                const end = (right - xmin) / (xmax - xmin) * pointer.width;
                verify(end - start > 4, "The test drag clears the chart's four-pixel horizontal threshold");
                const frames = layer.redrawCount;
                mouseDrag(pointer, start, pointer.height * .01, end - start, pointer.height * .98, Qt.LeftButton);
                tryVerify(() => Math.abs(axes.axisX.min - left) < (xmax - xmin) / pointer.width && Math.abs(axes.axisX.max - right) < (xmax - xmin) / pointer.width, 1000, "Real pointer zoom selects a known interior measured-data interval");
                tryVerify(() => chart.zoomX.length === 2 && layer.redrawCount > frames &&
                    Math.abs(layer.xMin - chart.zoomX[0]) < 1e-8 && Math.abs(layer.xMax - chart.zoomX[1]) < 1e-8,
                    3000, "The accepted pointer zoom reaches the settled drawing range");
            }
            // Stacked uses two authored samples per column, so the three-column
            // neighbourhood cannot include all eight samples of the repeating signal.
            zoom(30, data.mode === "stacked" ? 30 + layer.width / 20 : 90);
            const coarse = logicalImage(chart);
            const columns = Math.round(layer.width);
            let checkedGaps = 0;
            for (let column = 3; column < columns - 3; column += 17) {
                const left = axes.axisX.min + column / columns * (axes.axisX.max - axes.axisX.min);
                const right = axes.axisX.min + (column + 1) / columns * (axes.axisX.max - axes.axisX.min);
                const visible = [];
                for (let i = Math.ceil((left - 10) * 40); i <= Math.floor((right - 10) * 40 - 1e-8); ++i)
                    visible.push(values[((i % 8) + 8) % 8]);
                if (!visible.length)
                    continue;
                const low = Math.min(...visible), high = Math.max(...visible);
                if (data.mode === "stacked") {
                    const colour = Approved.colours(SettingsProof, "earth", "measured", 3, false, {
                        scan: true
                    })[1];
                    const expected = rgb(colour);
                    for (const intensity of [low, high]) {
                        const y = (axes.axisY.max - (stackedAt(1, 3, intensity / 255))) / (axes.axisY.max - axes.axisY.min) * layer.height;
                        const at = layer.mapToItem(chart, column + .5, y);
                        let hit = false;
                        for (let dx = -1; dx <= 1; ++dx)
                            for (let dy = -2; dy <= 2; ++dy)
                                hit = hit || ink(coarse.pixel(Math.floor(at.x) + dx, Math.floor(at.y) + dy), expected, chart.colors.chartBackground);
                        verify(hit, "A zoomed Stacked pixel column retains the true independently enumerated visible minimum and maximum");
                    }
                    const neighborWidth = (axes.axisX.max - axes.axisX.min) / columns;
                    const neighborhood = [];
                    for (let i = Math.ceil((left - neighborWidth - 10) * 40); i <= Math.floor((right + neighborWidth - 10) * 40 - 1e-8); ++i)
                        neighborhood.push(values[((i % 8) + 8) % 8]);
                    const minimum = Math.min(...neighborhood), maximum = Math.max(...neighborhood);
                    for (const outside of [minimum / 2, (maximum + 255) / 2].filter(value => value > 0 && value < 255)) {
                        ++checkedGaps;
                        const y = (axes.axisY.max - (stackedAt(1, 3, outside / 255))) / (axes.axisY.max - axes.axisY.min) * layer.height;
                        const at = layer.mapToItem(chart, column + .5, y);
                        verify(!ink(coarse.pixel(Math.floor(at.x), Math.floor(at.y)), expected, chart.colors.chartBackground), "A visible-range Stacked column has no spurious ink from extrema outside its actual visible samples");
                    }
                } else {
                    const table = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json")).viridis.colours;
                    const at = layer.mapToItem(chart, column + .5, (axes.axisY.max - 250) / (axes.axisY.max - axes.axisY.min) * layer.height);
                    compare(String(coarse.pixel(Math.floor(at.x), Math.floor(at.y))).toLowerCase(), table[high].toLowerCase(), "A zoomed Map column uses the true maximum of its visible raw samples rather than a stretched full-range envelope");
                }
            }
            if (data.mode === "stacked")
                verify(checkedGaps > 0, "The zoom reference exercises actual empty gaps outside the neighboring joined extrema");
            // The same fine samples are inside a real box wider than four pixels, including on the narrow test display.
            zoom(50, 50 + Math.max(.4, 8 * (axes.axisX.max - axes.axisX.min) / pointer.width));
            const frame = logicalImage(chart);
            let checked = 0;
            for (let i = 1600; i <= 1616; ++i) {
                const x = 10 + i / 40;
                if (x < axes.axisX.min || x > axes.axisX.max)
                    continue;
                const px = (x - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width;
                const intensity = values[i % 8];
                if (data.mode === "stacked") {
                    const at = layer.mapToItem(chart, px, (axes.axisY.max - (stackedAt(1, 3, intensity / 255))) / (axes.axisY.max - axes.axisY.min) * layer.height);
                    const expected = rgb(Approved.colours(SettingsProof, "earth", "measured", 3, false, {
                        scan: true
                    })[1]);
                    let hit = false;
                    for (let dx = -1; dx <= 1; ++dx)
                        for (let dy = -2; dy <= 2; ++dy)
                            hit = hit || ink(frame.pixel(Math.floor(at.x) + dx, Math.floor(at.y) + dy), expected, chart.colors.chartBackground);
                    verify(hit, "Below pixel resolution the actual zoomed Stacked line passes through each independently specified measured point");
                } else {
                    const at = layer.mapToItem(chart, px, (axes.axisY.max - 250) / (axes.axisY.max - axes.axisY.min) * layer.height);
                    const table = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json")).viridis.colours;
                    const pixelX = Math.floor(at.x), pixelY = Math.floor(at.y);
                    const column = Math.floor(layer.mapFromItem(chart, frame.pixelCentreX(pixelX), pixelY + .5).x);
                    const centre = axes.axisX.min + (column + .5) / Math.ceil(layer.width) * (axes.axisX.max - axes.axisX.min);
                    // ADR-0041 rule 5 samples the line joining points at the pixel centre.
                    const sample = (centre - 10) * 40, left = Math.floor(sample);
                    const low = values[left % values.length], high = values[(left + 1) % values.length];
                    const expected = rgb(table[Math.round(low + (sample - left) * (high - low))]);
                    const pixel = frame.pixel(pixelX, pixelY);
                    verify(pixel.a > .95 && ["r", "g", "b"].every(c => Math.abs(pixel[c] - expected[c]) <= 3 / 255),
                        "Below pixel resolution each Map column uses the authored line at its centre, without stretching the prior envelope");
                }
                ++checked;
            }
            verify(checked >= 15, "The fine zoom checks the independently known interior samples, including valleys lost by the full-range reduction");
        }
        Component {
            id: evolutionFactory
            EvolutionChart {
                width: 1100
                height: 760
                shown: true
            }
        }
        function test_owner_indicator_data() {
            const cases = [];
            for (const mode of ["stacked", "map", "evolution"])
                for (const dark of [false, true])
                    cases.push({
                        tag: mode + (dark ? "-dark" : "-light"),
                        mode,
                        dark
                    });
            return cases;
        }
        function test_owner_indicator(data) {
            if (data.mode !== "evolution") {
                const scan = open(data.mode, "rows");
                Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
                ready(scan);
                for (const row of [0, 2, 1]) {
                    Session.project.currentExperimentIndex = row;
                    selectionLabel(row);
                }
                return;
            }
            let layer, axes, pointer, marker, value;
            if (data.mode === "evolution") {
                const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/report_evolution/project"));
                verify(Session.openProject(root), "The Evolution indicator uses independently authored three-row saved fit results");
                chart = evolutionFactory.createObject(surface, {
                    project: Session.project
                });
                tryVerify(() => chart.fitted, 3000, "The real Evolution chart loads its saved independent parameter series");
                layer = findChild(chart, "evolution.points");
                axes = findChild(chart, "evolution.view");
                pointer = findChild(chart, "evolution.pointer");
                marker = findChild(chart, "evolution.current");
                value = 311.75;
            }
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            verify(layer !== null && axes !== null && pointer !== null && marker !== null, "Each scan chart supplies a real selected-pattern indicator and plot for pixel inspection");
            Session.project.currentExperimentIndex = 0;
            verify(waitForRendering(chart), "The initial indicator is rendered away from the next selected row");
            const opacity = marker.opacity;
            marker.opacity = 0;
            verify(waitForRendering(chart), "The indicator pixel observer captures the actual data underlay with only the prior indicator transparent");
            const background = logicalImage(chart);
            marker.opacity = opacity;
            const vertical = data.mode === "evolution";
            const position = vertical ? (value - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width : (axes.axisY.max - value) / (axes.axisY.max - axes.axisY.min) * layer.height;
            mouseClick(pointer, vertical ? position : pointer.width * .6, vertical ? pointer.height * .5 : position);
            tryCompare(Session.project, "currentExperimentIndex", 1, 1000, "Real chart input selects the middle independent dataset on every scan chart");
            verify(waitForRendering(chart), "The newly selected indicator has a completed actual frame");
            compare(vertical ? marker.width : marker.height, 4, "Every selected-pattern indicator occupies exactly four logical pixels");
            const children = marker.children.filter(item => item.visible && item.color !== undefined);
            compare(children.length, 3, "The unified indicator draws one core and two border strips");
            const sorted = children.sort((a, b) => (vertical ? a.x : a.y) - (vertical ? b.x : b.y));
            const samples = [];
            for (let index = 0; index < 3; ++index) {
                const strip = sorted[index], core = index === 1;
                compare(vertical ? strip.width : strip.height, core ? 2 : 1, "The selected indicator uses a two-pixel core and one-pixel borders");
                const colour = core ? (data.dark ? 1 : 0) : (data.dark ? 0 : 1);
                verify(["r", "g", "b"].every(c => Math.abs(strip.color[c] - colour) < 1e-9) && Math.abs(strip.color.a - (core ? 1 : .5)) <= 1 / 65535, "The actual core and half-transparent border use the exact owner colours for this theme" + "; strip=" + index + " expectedRGB=" + colour + " expectedAlpha=" + (core ? 1 : .5) + " readColour=" + strip.color + " readAlpha=" + strip.color.a);
                for (const along of [.25, .5, .75]) {
                    const at = strip.mapToItem(chart, vertical ? strip.width / 2 : strip.width * along, vertical ? strip.height * along : strip.height / 2);
                    const x = Math.floor(at.x), y = Math.floor(at.y), before = background.pixel(x, y);
                    samples.push({index, x, y, before, expected: ["r", "g", "b"].map(c => core ? colour : (colour + before[c]) / 2)});
                }
            }
            // The first rendered frame after the click can still show the underlay.
            const channels = ["r", "g", "b"];
            let mismatch, frame;
            try {
                tryVerify(() => {
                    surface.Window.window.update();
                    frame = logicalImage(chart);
                    mismatch = samples.find(sample => {
                        const pixel = frame.pixel(sample.x, sample.y);
                        return channels.some((c, i) => Math.abs(pixel[c] - sample.expected[i]) > 1 / 255);
                    });
                    return !mismatch;
                }, 1000, "One rendered frame composites the indicator core and both borders over the independent underlay");
            } finally {
                if (mismatch)
                    console.log("The last indicator frame missed its expected composite:",
                                JSON.stringify(mismatch), "read=" + frame.pixel(mismatch.x, mismatch.y));
            }
            const actualCentre = marker.mapToItem(layer, marker.width / 2, marker.height / 2);
            verify(Math.abs((vertical ? actualCentre.x : actualCentre.y) - position) <= 1, "The indicator centre follows the selected physical coordinate, rather than its top or left edge" + "; expected=" + position + " read=" + (vertical ? actualCentre.x : actualCentre.y));
        }
        function excludedButton(root) {
            return Render.descendants(root).find(item => item.visible && typeof item.checked === "boolean" && /exclud.*region|region.*exclud|Show only the included range/i.test(String(item.objectName) + " " + item.toolTip));
        }
        function test_owner_excluded_regions_data() {
            const rows = [];
            for (const mode of ["stacked", "map"]) {
                rows.push({
                    tag: mode,
                    mode,
                    scanOnly: false
                });
                rows.push({
                    tag: mode + "-scan",
                    mode,
                    scanOnly: true
                });
            }
            return rows;
        }
        function test_owner_excluded_regions(data) {
            const scan = open(data.mode, "excluded");
            ready(scan);
            const pattern = createTemporaryObject(patternReferenceFactory, surface, {
                experiment: Session.project.currentExperiment,
                visible: !data.scanOnly,
                shown: true
            });
            const other = createTemporaryObject(factory, surface, {
                project: Session.project,
                mode: data.mode === "map" ? "stacked" : "map",
                shown: true
            });
            verify(pattern !== null && other !== null, "The excluded-range actor reaches all three actual chart implementations");
            const roots = data.scanOnly ? [chart, other] : [pattern, chart, other], buttons = roots.map(excludedButton);
            const active = data.scanOnly ? 0 : 1;
            verify(buttons.every(item => item !== undefined), "Pattern, Stacked and Map expose the same included-range toggle");
            for (let index = 0; index < roots.length; ++index) {
                const control = buttons[index];
                const isPattern = roots[index] === pattern;
                const peer = Render.descendants(roots[index]).find(item => isPattern ? /toolbar.legend$/.test(item.objectName) : /toolbar.reset$/.test(item.objectName));
                compare(control.fontIcon, control.checked ? "ed:included-range" : "ed:full-range", "The included-range switch uses its actual state icon");
                compare(control.toolTip, "Show only the included range", "All three charts use the owner's exact included-range tooltip");
                verify(peer !== undefined && control.parent === peer.parent && Math.abs(control.mapToItem(roots[index], 0, 0).y - peer.mapToItem(roots[index], 0, 0).y) < 1, "The included-range toggle shares the actual Pattern legend/tooltip group or scan zoom/reset group");
            }
            const original = SettingsProof.text(Qt.resolvedUrl("file:" + Session.project.path), "experiments/d20.edi");
            function activate(index, wanted) {
                roots.forEach((root, at) => root.visible = at === index);
                const control = buttons[index];
                clickScanToggle(control, wanted);
                tryVerify(() => buttons.every(button => button.checked === wanted), 1000, "Real input on each chart updates the one shared included-range choice on all three charts");
                settledFrame(roots[index], "The shared included-range choice reaches an actual chart frame");
            }
            for (let index = 0; index < roots.length; ++index) {
                activate(index, true);
                const fresh = SettingsProof.restart('import QtQuick; import edi.app; QtObject { property bool allOn:Preferences.chartIncludedOnly }');
                verify(!fresh.error && fresh.allOn, "The single included-range setting exercised by all three actual chart controls survives a fresh production engine");
                activate(index, false);
            }
            activate(active, false);
            verify(waitForRendering(chart), "The excluded-data observer captures the real plot with equal dataset colours");
            const layer = named("layer"), axes = named("axes");
            const x = value => Math.round((value - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * (layer.width - 1));
            const traceY = stackedAt(0, 3, 64 / 255);
            const y = Math.round((axes.axisY.max - (data.mode === "map" ? 175 : traceY)) / (axes.axisY.max - axes.axisY.min) * (layer.height - 1));
            function sample(image, x, y) {
                const at = layer.mapToItem(chart, x, y);
                return image.pixel(Math.floor(at.x), Math.floor(at.y));
            }
            const full = logicalImage(chart), expected = rgb(Approved.colours(SettingsProof, "earth", "measured", 3, false, {
                scan: true
            })[0]);
            if (data.mode === "map")
                verify(String(sample(full, x(36), y)) !== String(sample(full, x(43), y)), "Off retains the independently different 32- and 64-count Map bands inside the excluded range");
            activate(active, true);
            const gap = logicalImage(chart), blank = sample(gap, x(41), y - 6);
            verify(blank.a > 0, "On draws a visible tint in the otherwise empty excluded gap");
            if (data.mode === "stacked")
                verify([-2, -1, 0, 1, 2].some(dy => ink(sample(full, x(42), y + dy), expected, blank)), "Off draws the independently coloured measured trace over the same excluded-region tint retained by On; expected=" + expected + "; blank=" + blank + "; geometry=" + [x(42), y, layer.patternHeight, axes.axisY.min, axes.axisY.max] + "; samples=" + [-3, -2, -1, 0, 1, 2, 3].map(dy => String(sample(full, x(42), y + dy))));
            for (let px = x(40); px <= x(44); ++px)
                for (let dy = -2; dy <= 2; ++dy)
                    compare(String(sample(gap, px, y + dy)), String(sample(gap, px, Math.floor(layer.height * .15))), "On removes all measured ink inside the independently specified excluded interval, leaving an empty uniformly tinted gap" + "; x=" + px + " y=" + (y + dy) + " read=" + sample(gap, px, y + dy) + " expected=" + sample(gap, px, Math.floor(layer.height * .15)) + " referenceY=" + Math.floor(layer.height * .15));
            const outside = Math.round(layer.height * .8);
            verify(String(sample(gap, x(30), outside)) === String(sample(full, x(30), outside)), "The included-range toggle preserves drawable data outside the independent excluded interval");
            compare(SettingsProof.text(Qt.resolvedUrl("file:" + Session.project.path), "experiments/d20.edi"), original, "A display toggle preserves the independently specified excluded scientific ranges");
        }
        Component {
            id: analysisFactory
            AnalysisPage {
                width: 1100
                height: 760
                current: true
            }
        }
        function openJoint(independent = false) {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project"));
            Input.joint(SettingsProof, root, independent);
            verify(Session.openProject(root), "The joint actor opens two independently specified nontrivial TOF banks");
            compare(Session.project.experiments.count, 2, "Both analytic joint banks retain project order");
            return root;
        }
        function test_joint_tab_availability_data() {
            return [
                {
                    tag: "scan",
                    kind: "scan",
                    enabled: true
                },
                {
                    tag: "joint",
                    kind: "joint",
                    enabled: true
                },
                {
                    tag: "single-multi",
                    kind: "single-multi",
                    enabled: false
                },
                {
                    tag: "single",
                    kind: "single",
                    enabled: false
                }
            ];
        }
        function test_joint_tab_availability(data) {
            if (data.kind === "joint" || data.kind === "single-multi")
                openJoint(data.kind === "single-multi");
            else {
                const root = SettingsProof.copyProject(Probe.repoUrl(data.kind === "scan" ? "tests/fixtures/scan_template/project" : "tests/fixtures/loop_parameter_ids/line-segment"));
                verify(Session.openProject(root), "The tab-availability control opens its real fitting-mode project");
            }
            chart = analysisFactory.createObject(surface);
            verify(chart !== null && waitForPolish(chart), "The real Analysis page lays out its mode-dependent tabs");
            for (const name of ["stacked", "map"]) {
                const tab = chart.mainTabs.find(item => item.objectName === "mainArea.tab." + name);
                verify(tab !== undefined, "Analysis has the actual " + name + " tab");
                compare(tab.visible, data.enabled, "ADR-0017: Stacked and Map are shown exactly for scans and joint fits");
                verify(!tab.visible || tab.enabled, "A shown Stacked or Map tab can be opened");
                if (data.enabled) {
                    mouseClick(tab, tab.width / 2, tab.height / 2);
                    verify(waitForRendering(chart), "Actual input opens each enabled scan or joint chart tab");
                }
            }
            const evolution = chart.mainTabs.find(item => item.objectName === "mainArea.tab.evolution");
            verify(evolution !== undefined, "The availability witness reaches the actual Evolution tab");
            compare(evolution.visible && evolution.enabled, data.kind === "scan", "Evolution remains scan-only after joint Stacked and Map are added");
            applicationWindow = applicationFactory.createObject(null);
            verify(applicationWindow !== null && waitForRendering(applicationWindow.contentItem), "The mode witness also renders the actual status bar");
            Ui.click(test, Probe, applicationWindow, "appBar.tab.analysis");
            const follow = findChild(applicationWindow, "statusBar.fit.follow");
            verify(data.kind !== "scan" || follow !== null, "The scan status bar supplies its Follow control");
            verify(data.kind === "scan" ? follow.visible : follow === null || !follow.visible && !follow.clickable && !follow.checked, "Follow is usable only for scans and cannot be activated for single or joint fits");
        }
        function test_parametric_charts_publish_during_the_fit_data() {
            return [{tag: "pattern"}, {tag: "meascalc"}, {tag: "evolution"}];
        }
        function test_parametric_charts_publish_during_the_fit(data) {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/scan_template/project"));
            const input = SettingsProof.text(root, "experiments/d20_scan/all594687.dat");
            verify(input.length > 0, "The live-chart scan uses the measured CoSiO fixture");
            for (let i = 0; i < 9; ++i)
                verify(SettingsProof.write(root, "experiments/d20_scan/live-" + i + ".dat", input),
                    "The private scan has enough measured points to open the tabs during a fit");
            verify(Session.openProject(root), "The app opens an unfitted multi-point scan");
            const project = Session.project;
            project.analysis.fittingMode = "joint";
            project.analysis.maxIterations = 8;
            const fit = project.fit;
            chart = analysisFactory.createObject(surface);
            tryVerify(() => chart && chart.pageViewItem, 3000, "The native Analysis page loads its views");
            const page = chart.pageViewItem;
            function openTab(key) {
                const tab = page.bar.itemAt(page.tabOf(key));
                verify(tab && tab.visible && tab.enabled, "The actual Analysis tab is available: " + key);
                mouseClick(tab, tab.width / 2, tab.height / 2);
                tryCompare(page, "currentKey", key, 1000, "One click opens the requested chart: " + key);
            }
            openTab("pattern");
            fit.start();
            tryVerify(() => fit.running && fit.iterations !== "", 8000,
                "The real Joint scan publishes an iteration before completion");
            if (data.tag !== "pattern")
                openTab(data.tag);
            function hasFitData() {
                if (data.tag === "evolution") {
                    const points = findChild(page, "evolution.points");
                    return points !== null && points.count > 1;
                }
                if (data.tag === "meascalc") {
                    const comparison = findChild(page, "measCalc.chart");
                    return comparison !== null && comparison.shown && comparison.hasData;
                }
                const pattern = findChild(page, "chart");
                const series = pattern ? Render.series(pattern) : [];
                return ["chart.series.calc", "chart.series.resid", "chart.series.bragg.0"].every(
                    name => series.some(line => line.objectName === name && line.count > 0));
            }
            let drawnWhileFitting = false;
            tryVerify(() => {
                if (fit.running && hasFitData())
                    drawnWhileFitting = true;
                return !fit.running && fit.scanFitted > 1;
            }, 20000, "The scan finishes and publishes multiple patterns");
            tryVerify(hasFitData, 4000, "The chart shows the completed fit without reselection: " + data.tag);
            verify(drawnWhileFitting, "The first chart opening displays live fitted data: " + data.tag);
        }
        function scanCell() {
            const row = Probe.rows(Session.project.parameters).find(each =>
                each.parameter.blockName === "phase" && each.parameter.uid === "cell.length_a");
            verify(row !== undefined, "The real project exposes the scan cell parameter");
            return row.parameter;
        }
        // Reset asks first, for Undo cannot bring the results back (ADR-0149).
        function resetFit() {
            const project = Session.project, questions = [];
            const receive = (id, name) => questions.push({id, name});
            project.oneWayAsked.connect(receive);
            try {
                project.fit.reset();
                tryVerify(() => questions.length > 0, 5000, "ADR-0149: Reset asks before it removes the results");
                compare(questions.map(question => question.name), ["statusBar.fit.resetDialog"],
                    "The reset's original project asks exactly one named question");
                verify(project.fit.canReset, "Nothing is removed before the answer");
                project.answerOneWay(questions[0].id, true);
                compare(questions.length, 1, "The Reset answer does not ask a second question");
            } finally {
                project.oneWayAsked.disconnect(receive);
            }
        }
        function replaceMeasuredBank(project, load) {
            askedOneWay.clear();
            verify(!load(), "ADR-0149: replacing the banked measurements waits for confirmation");
            compare(askedOneWay.count, 1, "The existing measurements give one replacement question");
            const question = askedOneWay.signalArguments[0];
            compare(question[1], "datasets.replaceData", "The question asks to replace the measured data of this bank");
            compare(project.startedDataLoad(), 0, "The question precedes any numbered data load");
            project.answerOneWay(question[0], true);
        }
        function scanSelect(index) {
            Session.project.currentExperimentIndex = index;
            tryVerify(() => Session.project.currentExperimentIndex === index &&
                Probe.datasetReady(Session.project) && Session.project.readyForEdit(), 5000,
                "The selected scan point becomes available for edits");
        }
        function scanTemplateCell(root) {
            return SettingsProof.text(root, "structures/phase.edi").match(/^_cell\.length_a\s+(\S+)/m)[1];
        }
        function scanRows(root) {
            const path = "analysis/results.csv";
            const receipt = SettingsProof.fileObservation(root, path);
            verify(!receipt.error, "The fitted scan rows remain readable");
            return receipt.exists ? SettingsProof.text(root, path).split(/\r?\n/)
                .filter(line => line && !line.startsWith("#")) : [];
        }
        function fitCompleteScan(root, expectReplacement) {
            const project = Session.project, fit = project.fit;
            const result = "analysis/results.csv";
            const record = "analysis/scan-run.json";
            const files = [result, record, "analysis/results_experiments.csv", "analysis/results-provenance.csv",
                "analysis/scan-notes.csv", "analysis/results_intensities.csv", "analysis/results_intensity_counts.csv"];
            const observe = () => files.map(file => SettingsProof.fileFacts(root, file));
            const before = observe(), phases = [], questions = [];
            verify(!fit.running, "The witness starts with an idle fit");
            compare(scanRows(root).length, expectReplacement ? 6 : 0,
                "Each Start fixture supplies the complete prior generation or an empty result set");
            compare(before[0].readable, expectReplacement, "Only the repeated fit has a readable prior result generation");
            const hearPhase = () => phases.push(fit.running);
            const hearQuestion = (id, name) => questions.push({id, name});
            const refusals = [];
            const hearError = () => {
                if (project.lastError !== "")
                    refusals.push(project.lastError);
            };
            fit.runningChanged.connect(hearPhase);
            project.oneWayAsked.connect(hearQuestion);
            project.lastErrorChanged.connect(hearError);
            try {
                fit.start();
                if (expectReplacement) {
                    tryVerify(() => {
                        compare(phases, [], "The repeated scan has not started before its answer");
                        compare(observe(), before, "Every earlier scan result keeps its bytes and timestamp until consent");
                        return questions.length > 0;
                    }, 5000, "Refitting every dataset asks before replacing its results (ADR-0149)");
                    compare(questions.map(question => question.name), ["statusBar.fit.againDialog"],
                        "The repeated scan gives exactly one consent question");
                    project.answerOneWay(questions[0].id, true);
                }
                tryVerify(() => phases.includes(true), 5000, "Start launches a real scan");
                tryVerify(() => phases.includes(false) && !fit.running && fit.outcome !== "", 15000,
                    "The newly started scan reaches its terminal outcome");
                compare(phases, [true, false], "The action starts and finishes exactly one fit");
                verify(["success", "maxIterations"].includes(fit.outcome),
                    "The scan completes its work, including the witness limited to one minimizer iteration: " + fit.outcome);
                verify(fit.canReset, "The completed result generation is available to Reset");
                const after = SettingsProof.fileFacts(root, result);
                verify(after.readable && (!expectReplacement || after.modified > before[0].modified),
                    "This fit writes a new results.csv generation even if the fitted rows are identical");
                const written = SettingsProof.fileFacts(root, record);
                verify(written.readable && (!expectReplacement || written.modified > before[1].modified) &&
                    written.modified >= after.modified, "This scan writes its own run record after its results");
                compare(refusals, [], "The project reports no refusal writing the new run");
                const run = JSON.parse(SettingsProof.text(root, record));
                compare([run.last, run.outcome, run.mixed], ["scan", "", false],
                    "The run record confirms the new scan completed without a run-level failure");
                compare(scanRows(root).length, 6, "The new generation holds all five fitted points");
                compare(questions.map(question => question.name), expectReplacement ? ["statusBar.fit.againDialog"] : [],
                    "Only the repeated scan asks for consent");
                verify(!SettingsProof.fileObservation(root, "analysis/scan-starts-used.csv").exists,
                    "A successful Fit writes no used-starts receipt");
            } finally {
                fit.runningChanged.disconnect(hearPhase);
                project.oneWayAsked.disconnect(hearQuestion);
                project.lastErrorChanged.disconnect(hearError);
            }
        }
        function verifyNoPendingFileState(root) {
            verify(!SettingsProof.text(root, "analysis/analysis.edi").includes("_parametric_fit_start."),
                "Saved analysis contains no pending scan start loop");
            verify(!SettingsProof.fileObservation(root, "analysis/scan-starts-used.csv").exists,
                "The project has no used-starts record");
        }
        function scanSaveWithPendingCount(root, pending, pressesDuringCalculation = 0, copy = null) {
            const warning = /\b(\d+) edits? not yet fitted will not be kept\b/;
            function warningCounts() {
                return Probe.rows(Session.loadWarnings).map(row => warning.exec(String(row.message)))
                    .filter(match => match !== null).map(match => Number(match[1]));
            }
            const before = warningCounts().length;
            if (pressesDuringCalculation > 0) {
                const outcomes = [];
                const settled = saved => outcomes.push(saved);
                Session.deferredSaveSettled.connect(settled);
                try {
                    for (let press = 0; press < pressesDuringCalculation; ++press) {
                        verify(Session.project.calculating, "Each Save is pressed during the same pending calculation");
                        const saved = copy === null ? Session.save() : Session.saveProjectAs(copy, false, true);
                        verify(!saved && Session.lastError === "", "Save waits for the last edit without refusing it");
                    }
                    tryVerify(() => outcomes.length > 0, 5000, "The waiting Save finishes after the calculation");
                    if (pressesDuringCalculation > 1) {
                        let queueDrained = false;
                        Qt.callLater(() => { queueDrained = true; });
                        tryVerify(() => queueDrained, 1000, "Both waiting requests have had a turn to resume");
                    }
                    compare(outcomes, [true], "The waiting requests settle as one successful Save");
                } finally {
                    Session.deferredSaveSettled.disconnect(settled);
                }
            } else {
                tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 5000,
                    "The last calculation finishes before ordinary Save");
                verify(Session.save(), "Ordinary Save writes the current project immediately");
            }
            const savedRoot = copy === null ? root : copy;
            verify(SettingsProof.fileObservation(savedRoot, "analysis/analysis.edi").exists,
                "The Save writes the scan analysis at the requested destination");
            verifyNoPendingFileState(savedRoot);
            compare(warningCounts().slice(before), pending > 0 ? [pending] : [],
                "Save warns exactly once with the number of unfitted edits, or gives no warning when none are pending");
        }
        function test_scan_value_edit_lifecycle_data() {
            return ["sequential", "independent", "joint"].map(mode => ({tag: mode}));
        }
        function test_scan_value_edit_lifecycle(data) {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/cubic"));
            verify(Session.openProject(root), "The app opens the frozen scan project");
            Session.project.analysis.fittingMode = data.tag;
            scanCell().value = 4.11;
            scanSaveWithPendingCount(root, 0);
            const template = scanTemplateCell(root);
            verify(/^4\.11(?:\(\))?$/.test(template), "An edit with no results changes the template");
            fitCompleteScan(root, false);
            const first = scanRows(root);
            scanSelect(1);
            const fitted = scanCell().value;
            scanCell().value = 4.217;
            compare(scanCell().value, 4.217, "The fitted edit appears while the project is open");
            scanSaveWithPendingCount(root, 1, data.tag === "joint" ? 1 : 0);
            compare(scanCell().value, 4.217, "Save leaves the pending edit in the running model");
            compare(scanTemplateCell(root), template, "Save leaves the fitted edit out of the template");
            compare(scanRows(root), first, "Save leaves the fitted edit out of the result generation");
            Session.project.undo();
            compare(scanCell().value, fitted, "Undo restores the shown row value before Fit");
            scanSaveWithPendingCount(root, 0);

            scanCell().value = 4.217;
            scanSelect(2);
            const fittedSecond = scanCell().value;
            scanCell().value = 4.24;
            scanSaveWithPendingCount(root, 2);
            Session.closeProject();
            verify(Session.openProject(root), "The app can reopen the saved project without pending state");
            scanSelect(1);
            compare(scanCell().value, fitted, "Reopen shows the first published row value");
            scanSelect(2);
            compare(scanCell().value, fittedSecond, "Reopen drops the second pending edit too");
            compare(scanRows(root), first, "Reopen keeps the published results");
            scanSaveWithPendingCount(root, 0);

            const wasFree = scanCell().free;
            scanCell().free = !wasFree;
            compare(scanCell().free, !wasFree, "The fitted point can still change the template Free flag");
            scanSaveWithPendingCount(root, 0);
            const afterFree = scanTemplateCell(root);
            verify(afterFree !== template && /^4\.11(?:\(\))?$/.test(afterFree),
                "Free changes the saved flag and retains the template value");
            Session.project.undo();
            Session.project.analysis.fittingMode = data.tag === "sequential" ? "independent" : "sequential";
            scanSaveWithPendingCount(root, 0);
            compare(scanTemplateCell(root), template, "Changing mode retains the template value");
            Session.project.undo();

            scanSelect(1);
            scanCell().value = 4.217;
            tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 5000,
                "The staged edit has finished calculating before Reset clears its results");
            resetFit();
            tryVerify(() => !Session.project.fit.canReset && scanRows(root).length === 0, 5000,
                "Reset removes the fitted results");
            scanSaveWithPendingCount(root, 0);
            compare(scanTemplateCell(root), template, "Reset retains the saved template");
            Session.project.undo();
            tryVerify(() => Session.project.readyForEdit(), 5000,
                "Any remaining template Undo settles before observing the cleared scan");
            compare(scanRows(root), [], "Undo cannot republish the results removed by Reset");
            verify(!Session.project.fit.canReset, "Undo keeps the scan's reset result state");
            scanSaveWithPendingCount(root, 0);
            fitCompleteScan(root, false);
            compare(scanRows(root), first, "Fit after Reset reproduces the untouched template fit");
        }
        function test_scan_edit_consumption_data() {
            return ["sequential", "independent", "joint"].map(mode => ({tag: mode}));
        }
        function test_scan_edit_consumption(data) {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/cubic"));
            const analysis = "analysis/analysis.edi";
            const configured = SettingsProof.text(root, analysis).split("loop_")[0]
                .replace("_fitting_mode.type joint", "_fitting_mode.type " + data.tag)
                .replace("_minimizer.max_iterations 100", "_minimizer.max_iterations 1");
            verify(SettingsProof.write(root, analysis, configured), "The fit is limited to one iteration so the start has an observable effect");
            verify(Session.openProject(root), "The live subject opens the same nonlinear scan data as each control");
            fitCompleteScan(root, false);
            function cellValue(path) {
                const rows = scanRows(path);
                const keys = rows[0].split(",");
                const index = keys.indexOf("phase.cell.length_a");
                const row = rows.find(line => /^["']?scan\/p1\.xy["']?,/.test(line));
                verify(index >= 0 && row !== undefined, "The replacement generation publishes the selected cell by point and name");
                return Number(row.split(",")[index]);
            }
            const controls = [], actual = [];
            const authoredEdit = 4.31;
            // Exercise Undo from a published row before the repeat-edit trial can leave an
            // unconsumed edit after a failed solve.
            for (const action of ["edit", "none", "undo", "same-value"]) {
                scanSelect(1);
                const rowValue = cellValue(root);
                if (action === "undo")
                    compare(scanCell().value, rowValue, "The Undo trial starts from the saved fitted row");
                controls.push(SettingsProof.copyProject(root));
                if (action !== "none") {
                    scanCell().value = authoredEdit;
                    compare(scanCell().value, authoredEdit, "The requested value is staged over the chosen row");
                }
                if (action === "undo") {
                    Session.project.undo();
                    compare(scanCell().value, rowValue, "Undo restores the row start before the solver runs");
                }
                fitCompleteScan(root, true);
                actual.push(cellValue(root));
            }
            scanSaveWithPendingCount(root, 0);
            const expected = controls.map(control => {
                Session.closeProject();
                verify(Session.openProject(control), "A fresh control opens the same preceding result generation without a pending edit");
                fitCompleteScan(control, true);
                return cellValue(control);
            });
            verify(Math.abs(actual[0] - expected[0]) > 1e-4, "The first live edit changes the real fit relative to the row-only start");
            fuzzyCompare(actual[1], expected[1], 1e-6, "A repeat in the same session starts from its own row after consumption");
            fuzzyCompare(actual[2], expected[2], 1e-6, "Fit after Undo reproduces the row-only start and result");
            verify(Math.abs(actual[3] - expected[3]) > 1e-4, "Entering the identical edited value again affects the fit once more");
        }
        function test_choosing_a_dataset_while_a_scan_is_fitted_again_data() {
            return ["sequential", "independent", "joint"].map(mode => ({tag: mode}));
        }
        function test_choosing_a_dataset_while_a_scan_is_fitted_again(data) {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/cubic"));
            const analysis = "analysis/analysis.edi";
            const configured = SettingsProof.text(root, analysis).split("loop_")[0]
                .replace("_fitting_mode.type joint", "_fitting_mode.type " + data.tag);
            verify(SettingsProof.write(root, analysis, configured), "The scan is set to the requested fitting mode");
            verify(Session.openProject(root), "The five-point scan opens");
            fitCompleteScan(root, false);
            const project = Session.project, fit = project.fit, questions = [], errors = [], shown = [];
            const hearQuestion = id => questions.push(id);
            const hearError = () => {
                if (project.lastError !== "")
                    errors.push(project.lastError);
            };
            const hearRefusal = text => shown.push(text);
            let started = false, told = false;
            const hearRun = () => {
                started = started || fit.running;
                told = fit.running && fit.scanProcessed === 5;
            };
            project.oneWayAsked.connect(hearQuestion);
            project.lastErrorChanged.connect(hearError);
            project.refused.connect(hearRefusal);
            fit.runningChanged.connect(hearRun);
            fit.scanProcessedChanged.connect(hearRun);
            try {
                fit.start();
                tryVerify(() => questions.length > 0, 5000, "A repeated fit asks before it replaces the results (ADR-0149)");
                project.answerOneWay(questions[0], true);
                // The app replaces its own results while the user looks through the datasets.
                // The run replaces the results before it tells of them. One choice in every turn of the event loop, from
                // its start until it has told of all five datasets, meets that moment however fast the fit is.
                let choices = 0;
                const giveUp = Date.now() + 15000;
                while ((!started || fit.running) && Date.now() < giveUp) {
                    if (fit.running && !told)
                        project.currentExperimentIndex = ++choices % 5;
                    wait(0);
                }
                verify(started && !fit.running, "The fit ends while datasets are chosen");
                tryVerify(() => fit.outcome !== "", 5000, "The repeated fit has an outcome");
                verify(choices > 5, "Every dataset is chosen during the fit");
                compare(shown, [], "The user is told of no outside change: the app wrote the results itself");
                compare(errors, [], "Every dataset chosen during the fit can be read");
            } finally {
                fit.runningChanged.disconnect(hearRun);
                fit.scanProcessedChanged.disconnect(hearRun);
                project.oneWayAsked.disconnect(hearQuestion);
                project.lastErrorChanged.disconnect(hearError);
                project.refused.disconnect(hearRefusal);
            }
        }
        Component {
            id: scanEditParameters
            ParametersGroup {
                width: 900
                tableViewportHeight: 240
            }
        }
        function test_scan_drag_and_unfitted_point_data() {
            return ["sequential", "independent", "joint"].map(mode => ({tag: mode}));
        }
        function test_scan_drag_and_unfitted_point(data) {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/cubic"));
            const results = "analysis/results.csv";
            verify(Session.openProject(root), "The private five-point scan opens in the app");
            Session.project.analysis.fittingMode = data.tag;
            scanSaveWithPendingCount(root, 0);
            fitCompleteScan(root, false);
            Session.closeProject();
            const full = SettingsProof.text(root, results).split(/\r?\n/);
            const remains = full.filter(line => !/^["']?scan\/p4\.xy["']?,/.test(line));
            compare(remains.length + 1, full.length, "The source has one row for the last point");
            verify(SettingsProof.write(root, results, remains.join("\n")), "The private scan retains results for four points");
            verify(Session.openProject(root), "The app reopens the scan with a genuine missing row");
            const project = Session.project;
            scanSelect(4);
            const original = scanCell().value;
            const panel = scanEditParameters.createObject(surface, {project, selected: scanCell()});
            verify(panel !== null && waitForPolish(panel), "The production Parameters slider is laid out");
            const slider = findChild(panel, "parameters.slider");
            verify(slider && slider.enabled && slider.handle, "The real value slider accepts a pointer drag");
            const thumb = slider.handle.mapToItem(slider, slider.handle.width / 2, slider.handle.height / 2);
            const delta = (thumb.x < slider.width / 2 ? 1 : -1) * slider.width / 5;
            mousePress(slider, thumb.x, thumb.y);
            verify(slider.pressed, "The pointer presses the production slider handle");
            mouseMove(slider, thumb.x + delta, thumb.y);
            mouseRelease(slider, thumb.x + delta, thumb.y);
            tryVerify(() => scanCell().value !== original, 2000, "The drag changes the unfitted point's pending value");
            panel.destroy();
            scanSaveWithPendingCount(root, 1);
            compare(SettingsProof.text(root, results), remains.join("\n"), "Save preserves the other points' rows");
            project.undo();
            compare(scanCell().value, original, "One Undo restores the selected point after the drag");
            scanSaveWithPendingCount(root, 0);
        }
        function test_parametric_shared_edit_uses_shown_value() {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/cubic"));
            verify(Session.openProject(root), "The app opens the Joint scan project before sharing the cell");
            fitCompleteScan(root, false);
            scanSelect(1);
            const fitted = scanCell().value;
            const originalFree = scanCell().free;
            const template = scanTemplateCell(root);
            verify(Math.abs(fitted - parseFloat(template)) > 1e-6, "The shown fitted value differs from the template");
            scanCell().shared = true;
            verify(scanCell().shared, "Shared applies to the fitted parameter");
            compare(scanCell().free, originalFree, "Sharing keeps the group's Free flag");
            scanSelect(2);
            compare(scanCell().value, fitted, "Every point shows the value of the copy that was shared");
            scanSaveWithPendingCount(root, 1);
            verify(SettingsProof.text(root, "analysis/analysis.edi").includes("phase.cell.length_a"),
                "Save persists the Shared name independently of its pending value");
            scanCell().value = 4.217;
            scanSelect(0);
            compare(scanCell().value, 4.217, "Every point shows the replacement shared start");
            scanSaveWithPendingCount(root, 1);
            Session.project.undo();
            compare(scanCell().value, fitted, "Undo restores the preceding in-memory shared value");
            Session.project.undo();
            verify(!scanCell().shared, "Undo of sharing restores the original unshared model");
            scanSaveWithPendingCount(root, 0);
            compare(scanTemplateCell(root), template, "The template survives sharing and both Undo operations");

            scanSelect(1);
            scanCell().shared = true;
            tryVerify(() => !Session.project.calculating && Session.project.readyForEdit(), 5000,
                "Sharing finishes before typing the replacement start");
            const copy = Qt.resolvedUrl(SettingsProof.emptyDirectory().toString() + "/saved-scan");
            scanCell().value = 4.217;
            scanSaveWithPendingCount(root, 1, 2, copy);
            compare(scanTemplateCell(copy), template, "A waiting scan copy retains the saved template value");
            scanSaveWithPendingCount(root, 1);
            Session.closeProject();
            verify(Session.openProject(root), "The app reopens the saved Shared declaration");
            scanSelect(1);
            verify(scanCell().shared, "The Shared declaration survives reopen");
            verify(scanCell().value !== 4.217, "Reopen drops the pending Shared value");
            scanSaveWithPendingCount(root, 0);
        }
        function test_scan_reset_replays_first_fit_data() {
            return [{tag: "sequential"}, {tag: "independent"}, {tag: "joint"}];
        }
        function test_scan_reset_replays_first_fit(data) {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/cubic"));
            verify(Session.openProject(root), "The app opens the frozen scan through the real project loader");
            const project = Session.project;
            project.analysis.fittingMode = data.tag;
            const fit = project.fit;
            function rows() {
                const receipt = SettingsProof.fileObservation(root, "analysis/results.csv");
                verify(!receipt.error, "The results file observation remains readable");
                if (!receipt.exists)
                    return [];
                return SettingsProof.text(root, "analysis/results.csv")
                    .split(/\r?\n/).filter(line => line.length && !line.startsWith("#"));
            }
            fit.start();
            tryVerify(() => !fit.running && fit.canReset && rows().length === 6, 12000,
                "The first fit publishes one header and every point");
            const first = rows();
            Ui.saveProject(this, Session, "The app saves the project with results before Reset");
            resetFit();
            tryVerify(() => !fit.canReset && rows().length === 0, 5000,
                "The real Reset discards the completed result generation");
            fit.start();
            tryVerify(() => !fit.running && fit.canReset && rows().length === 6, 12000,
                "Fit after Reset processes the complete scan again");
            compare(rows(), first, "Fit after the app Reset reproduces the first fitted rows");
        }
        function test_parametric_fit_reports_one_outcome() {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/parametric_series/cubic"));
            verify(Session.openProject(root), "The status test opens an actual multi-file scan");
            const project = Session.project;
            project.analysis.fittingMode = "joint";
            project.analysis.maxIterations = 1;
            project.analysis.chiSquareTolerance = 1e-12;
            project.analysis.shiftTolerance = 1e-12;
            applicationWindow = applicationFactory.createObject(null);
            verify(applicationWindow !== null && waitForRendering(applicationWindow.contentItem), "The actual application renders the fit status");
            const fit = project.fit;
            fit.start();
            tryVerify(() => !fit.running && fit.scanFitted > 1, 15000, "The forced stop still publishes multiple fitted files");
            compare(fit.outcome, "maxIterations", "One Joint scan solve reports its iteration limit");
            const values = findChild(applicationWindow, "statusBar.fit.values");
            verify(values !== null, "The real status bar supplies the displayed fit metrics");
            verify(!values.children.some(item => item.shown && item.keyText === "Failed"), "A joint stop never appears as a tally of failed files");

            const results = findChild(applicationWindow, "fit.results");
            verify(results !== null, "The real app provides a fit results window");
            results.open();
            tryCompare(results, "opened", true, 2000, "The fit results window shows the finished scan");
            const summary = Probe.rows(findChild(results, "fit.results.list").sourceModel);
            compare(summary.filter(row => row.outcome !== "").length, 1,
                "The results window assigns one outcome to the entire Joint scan");
            verify(!summary.some(row => ["Files fitted", "Converged", "Failed"].includes(row.metric)),
                "The Joint scan results window does not summarize patterns as separate outcomes");
            results.close();

            const dialog = findChild(applicationWindow, "fit.error");
            verify(dialog !== null && !dialog.opened, "A completed scan with readable results raises no fit error");
            fit.resultsUnreadable("results read-back failed");
            tryCompare(dialog, "opened", true, 2000, "The real results-read failure signal opens the error dialog");
            compare(dialog.title, "The fit ran, but its results could not be read", "The dialog distinguishes read-back failure from a refused fit");
        }
        function test_joint_labels_outside_axis_data() {
            const rows = [];
            for (const mode of ["stacked", "map"])
                for (const dark of [false, true])
                    rows.push({
                        tag: mode + (dark ? "-dark" : "-light"),
                        mode,
                        dark
                    });
            return rows;
        }
        function test_joint_labels_outside_axis(data) {
            openJoint();
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            chart = factory.createObject(surface, {
                project: Session.project,
                mode: data.mode
            });
            const scan = Session.project.scanViews;
            ready(scan);
            // Choosing the map's direction left the pointer over the plot, whose read-out names the dataset under it.
            mouseMove(chart, 1, 1);
            tryCompare(findChild(chart, "scanView." + data.mode + ".hover"), "visible", false, 2000, "No read-out is shown while the pointer is off the plot");
            const layer = named("layer"), axes = named("axes"), origin = layer.mapToItem(chart, 0, 0);
            compare(axes.axisY.visible, false, "Joint experiment names replace the entire numeric y axis on both views");
            const expected = Approved.colours(SettingsProof, "earth", "measured", 2, data.dark, {
                scan: true
            });
            for (let row = 0; row < 2; ++row) {
                const name = ["expt_n2", "expt_s2"][row];
                const labels = Render.texts(chart).filter(item => item.text === name);
                compare(labels.length, 1, "Each joint experiment has exactly one actual visible name, without a duplicate inside the plot");
                const label = labels[0], left = label.mapToItem(chart, 0, 0), right = label.mapToItem(chart, label.width, label.height);
                verify(left.x >= 0 && right.x < origin.x, "Every complete joint experiment name lies outside the plot to the left of its y axis");
                const centre = label.mapToItem(chart, label.width / 2, data.mode === "stacked" ? label.height : label.height / 2).y;
                const coordinate = data.mode === "stacked" ? stackedAt(row, 2, 0) : row;
                const wanted = origin.y + (axes.axisY.max - coordinate) / (axes.axisY.max - axes.axisY.min) * layer.height;
                verify(Math.abs(centre - wanted) <= 1, "Each joint label ends at its Stacked baseline or is centred on its Map row");
                tryCompare(label, "color", data.mode === "map" && row === Session.project.currentExperimentIndex ? Style.Colors.themeAccent : rgb(expected[row]), 2000, "Each joint dataset name settles to its dataset colour or the selected bold accent in both themes");
                let parent = label.parent;
                while (parent && parent.segments === undefined)
                    parent = parent.parent;
                verify(parent !== null && parent.segments !== undefined, "The joint name belongs to an actual icon-and-name row");
                const icons = experimentIcons(parent);
                compare(icons.length, 1, "Every outside joint row label has exactly one real experiment icon");
                verify(parent.segments.some(piece => piece.icon === "ed:experiment"), "The joint row uses the shared experiment icon");
                tryCompare(icons[0], "color", rgb(expected[row]), 2000, "The experiment icon retains its independent dataset colour, including on the selected row");
                verify(icons[0].mapToItem(chart, icons[0].width, 0).x <= left.x, "The experiment icon precedes its name outside the axis");
                const frame = logicalImage(chart);
                for (const item of [label, icons[0]]) {
                    const inkColour = item === label && data.mode === "map" && row === Session.project.currentExperimentIndex ?
                        Style.Colors.themeAccent : rgb(expected[row]);
                    const at = item.mapToItem(chart, 0, 0);
                    let painted = false;
                    for (let x = Math.ceil(at.x); x < Math.floor(at.x + item.width) && !painted; ++x)
                        for (let y = Math.ceil(at.y); y < Math.floor(at.y + item.height) && !painted; ++y)
                            painted = ink(frame.pixel(x, y), inkColour, chart.colors.chartBackground);
                    verify(painted, "Both the outside joint icon and name have actual drawable ink in the dataset colour");
                }
            }
        }
        function test_joint_rows_and_common_d_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_joint_rows_and_common_d(data) {
            openJoint();
            Preferences.scanMapColours = "viridis";
            chart = factory.createObject(surface, {
                project: Session.project,
                mode: data.mode
            });
            const scan = Session.project.scanViews;
            ready(scan);
            exposeStack();
            compare(scan.count, 2, "Joint chart rows cover every project experiment exactly once");
            compare(scan.rowOf(0), 0, "The first joint experiment occupies index zero rather than a scan coordinate");
            compare(scan.rowOf(1), 1, "The second joint experiment follows the first in project order");
            fuzzyCompare(scan.xMin, 813, 1e-6, "The native joint range starts at the first bank's own offset plus calibrated d minimum");
            fuzzyCompare(scan.xMax, 6981, 1e-6, "The native joint range covers the second bank's distinct calibrated maximum");
            const names = Probe.rows(Session.project.experiments).map(row => String(row.name));
            compare(names.join(","), "expt_n2,expt_s2", "The independent joint fixture retains its declared experiment names in project order");
            const texts = Render.texts(chart).map(item => item.text).join(" ");
            verify(names.length === 2 && names.every(name => name !== "" && texts.includes(name)), "Joint rows are visibly labelled by their real experiment names in project order");
            const selector = axisControl("x");
            tryVerify(() => selector.enabled, 8000, "Real calculated bank d coordinates become selectable");
            choose(selector, 1);
            const axes = named("axes"), layer = named("layer");
            tryVerify(() => Math.abs(axes.axisX.min - .8) < 1e-5 && Math.abs(axes.axisX.max - 2.8) < 1e-5, 2000, "Both nontrivial TOF calibrations share the independently known physical d range" + "; expected=[0.8,2.8] observedAtPollStart=" + JSON.stringify([axes.axisX.min, axes.axisX.max]) + " selector=" + selector.displayText);
            Session.project.currentExperimentIndex = 0;
            verify(waitForRendering(chart), "The joint d view has a completed actual frame");
            const frame = logicalImage(chart), measured = Approved.activeColours(SettingsProof, "main", false);
            const peakColour = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json")).viridis.colours[255];
            for (let row = 0; row < 2; ++row) {
                const x = (1.8 - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width;
                const y = data.mode === "stacked" ? stackedAt(row, 2, 1) : row;
                const at = layer.mapToItem(chart, x, (axes.axisY.max - y) / (axes.axisY.max - axes.axisY.min) * layer.height + (data.mode === "map" ? (row === 0 ? -5 : 5) : 0));
                const expected = rgb(data.mode === "stacked" ? measured[row] : peakColour);
                let hit = false;
                for (let dx = -2; dx <= 2; ++dx)
                    for (let dy = -2; dy <= 2; ++dy)
                        hit = hit || (data.mode === "map" ?
                            String(frame.pixel(Math.round(at.x) + dx, Math.round(at.y) + dy)).toLowerCase() === peakColour.toLowerCase() :
                            ink(frame.pixel(Math.round(at.x) + dx, Math.round(at.y) + dy), expected, chart.colors.chartBackground));
                verify(hit, "Each bank's independently placed peak aligns at physical d=1.8 on the same actual chart scale" + "; row=" + row + " expectedPeakD=1.8 readDomain=" + JSON.stringify([axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max]) + " centre=" + JSON.stringify(at) + " expectedColour=" + expected + " sampleWindow=" + JSON.stringify(Array.from({
                    length: 25
                }, (_, i) => ({
                            x: Math.round(at.x) + i % 5 - 2,
                            y: Math.round(at.y) + Math.floor(i / 5) - 2,
                            colour: String(frame.pixel(Math.round(at.x) + i % 5 - 2, Math.round(at.y) + Math.floor(i / 5) - 2))
                        }))));
            }
            const pointer = named("pointer");
            const py = (axes.axisY.max - 1) / (axes.axisY.max - axes.axisY.min) * pointer.height;
            mouseClick(pointer, pointer.width * .4, Math.max(2, py));
            tryCompare(Session.project, "currentExperimentIndex", 1, 1000, "Actual joint-chart input selects the second real experiment");
            selectionLabel(1);
        }
        function rgb(hex) {
            return Qt.rgba(parseInt(hex.slice(1, 3), 16) / 255, parseInt(hex.slice(3, 5), 16) / 255, parseInt(hex.slice(5, 7), 16) / 255, 1);
        }
        Component {
            id: metricsFactory
            FontMetrics {}
        }
        function test_owner_selector_widths_data() {
            return [
                {
                    tag: "pattern",
                    mode: "pattern"
                },
                {
                    tag: "stacked",
                    mode: "stacked"
                },
                {
                    tag: "map",
                    mode: "map"
                }
            ];
        }
        function test_owner_selector_widths(data) {
            const scan = open(data.mode === "pattern" ? "stacked" : data.mode);
            ready(scan);
            if (data.mode === "pattern") {
                chart.destroy();
                chart = patternReferenceFactory.createObject(surface, {
                    experiment: Session.project.currentExperiment,
                    visible: true,
                    shown: true
                });
                verify(chart !== null && waitForPolish(chart) && waitForRendering(chart), "The width witness lays out the actual Pattern toolbar");
            }
            const controls = Render.descendants(chart).filter(item => item.visible && item.count > 1 && typeof item.textAt === "function" && String(item.objectName).includes("toolbar"));
            verify(controls.length >= 2, "Each chart has distinct real toolbar selectors for the independent width witness");
            const widths = [];
            for (const control of controls) {
                const metrics = createTemporaryObject(metricsFactory, surface, {
                    font: control.font
                });
                verify(metrics !== null, "The selector width witness measures its actual Qt font independently");
                const entries = [];
                for (let i = 0; i < control.count; ++i)
                    entries.push(control.textAt(i));
                for (const text of control.closedTexts || [])
                    entries.push(text);
                const popupText = Array.from({length: control.count}, (_, i) => control.textAt(i));
                const measure = texts => Math.ceil(Math.max(...texts.map(text => metrics.advanceWidth(String(text)))));
                const compact = data.mode === "pattern" ? control.objectName === "chart.toolbar.measuredStyle" :
                    !control.objectName.endsWith(".colourMap");
                const maximum = measure(compact ? [control.displayText] : entries);
                const label = control.contentItemLabel;
                verify(label !== undefined, "The actual selector exposes its rendered text padding and arrow clearance");
                const clearance = label.leftPadding + label.rightPadding + control.leftPadding + control.rightPadding;
                verify(Math.abs(control.popup.width - (measure(entries) + clearance)) <= 1 &&
                    control.popup.width >= measure(popupText) + clearance - 1,
                    "The open list fits the independently measured longest entry and normal clearance");
                verify(Math.abs(control.width - (maximum + clearance)) <= 1, "Every closed toolbar combobox fits the text required by its layout and normal arrow/padding, with at most one pixel of rounding room; selector=" + control.objectName + " width=" + control.width + " expected=" + (maximum + clearance) + " entries=" + JSON.stringify(entries) + " font=" + JSON.stringify(control.font) + " measuredFont=" + JSON.stringify(metrics.font) + " cachedLongest=" + control.widestEntry + " maximumTextWidth=" + maximum + " clearanceSum=" + clearance + " paddings=" + JSON.stringify({
                    labelLeft: label.leftPadding,
                    labelRight: label.rightPadding,
                    controlLeft: control.leftPadding,
                    controlRight: control.rightPadding
                }));
                widths.push(control.width);
            }
            verify(Math.max(...widths) - Math.min(...widths) > 1, "Unequal longest texts produce individual selector widths rather than one shared width");
        }
        function test_joint_user_chosen_axes_data() {
            const rows = [];
            for (const mode of ["stacked", "map"])
                for (const axes of ["tof", "cwl", "mixed"])
                    rows.push({
                        tag: mode + "-" + axes,
                        mode,
                        axes
                    });
            return rows;
        }
        function test_joint_user_chosen_axes(data) {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project"));
            Input.joint(SettingsProof, root, false, data.axes);
            verify(Session.openProject(root), "Every native-axis witness opens independently calibrated real joint experiments: " + Session.lastError);
            const page = createTemporaryObject(analysisFactory, surface, {
                visible: true,
                current: true
            });
            verify(page !== null, "The any-joint gate reaches the actual Analysis tab declarations");
            for (const mode of ["stacked", "map"])
                tryVerify(() => {
                    const tab = page.mainTabs.find(item => item.objectName === "mainArea.tab." + mode);
                    return tab && Ui.rendered(tab) && tab.enabled;
                }, 2000, "The shown Analysis page exposes enabled Stacked and Map tabs for each independently calibrated joint fit");
            page.destroy();
            chart = factory.createObject(surface, {
                project: Session.project,
                mode: data.mode
            });
            const scan = Session.project.scanViews;
            ready(scan);
            compare(scan.count, 2, "Every real joint-fit axis witness draws both measured experiments");
            const selector = axisControl("x");
            const entries = [];
            for (let i = 0; i < selector.count; ++i)
                entries.push(selector.textAt(i));
            const dIndex = entries.findIndex(text => /^(?:x:\s*)?d(?:$|[ -])/.test(text));
            verify(dIndex >= 0, "Every joint fit offers physical d as a user-selectable common quantity");
            if (data.axes === "mixed") {
                compare(entries.length, 3, "Mixed native banks offer the three shared physical projections");
                verify(dIndex === 0 && /^x: Q$/.test(entries[1]) && /sin.*[θ].*λ/.test(entries[2]) &&
                    !entries.some(text => /TOF|2θ|two.theta/i.test(text)),
                    "Mixed axes offer d-spacing, Q and sin(theta)/lambda without either bank's native quantity");
                const axes = named("axes");
                tryVerify(() => Math.abs(axes.axisX.min - .8) < 1e-5 && Math.abs(axes.axisX.max - 3.2) < 1e-5, 8000, "A mixed native-axis fit actually draws the independently computed common d union" + "; expected=[0.8,3.2] observedAtPollStart=" + JSON.stringify([axes.axisX.min, axes.axisX.max]) + " entries=" + JSON.stringify(entries) + " readIndex=" + selector.currentIndex);
            } else {
                const nativeIndex = entries.findIndex(text => data.axes === "tof" ? /TOF/i.test(text) : /2θ|two.theta/i.test(text));
                verify(nativeIndex >= 0 && nativeIndex !== dIndex, "A shared native quantity remains available beside d, regardless of how well the banks align visually");
                tryVerify(() => selector.enabled, 8000, "A real joint calculation makes both physical/native choices usable");
                const native = data.axes === "tof" ? [813, 6981] : [Math.asin(1.54 / 6.4) * 360 / Math.PI, Math.asin(1.87 / 2.4) * 360 / Math.PI];
                for (const index of [nativeIndex, dIndex, nativeIndex]) {
                    choose(selector, index);
                    const axes = named("axes"), expected = index === nativeIndex ? native : data.axes === "tof" ? [.8, 2.8] : [1.2, 3.2];
                    tryVerify(() => Math.abs(axes.axisX.min - expected[0]) < 1e-5 && Math.abs(axes.axisX.max - expected[1]) < 1e-5, 2000, "Actual joint-axis input uses every bank's own native or independently calibrated d coordinates in both directions" + "; expected=" + JSON.stringify(expected) + " observedAtPollStart=" + JSON.stringify([axes.axisX.min, axes.axisX.max]) + " selectedIndex=" + index + " readIndex=" + selector.currentIndex + " readText=" + selector.displayText);
                }
            }
        }
        function choosePreference(label, wanted) {
            const box = preferenceColour(label);
            let index = -1;
            for (let i = 0; i < box.count; ++i)
                if (String(box.textAt(i)).toLowerCase() === wanted.toLowerCase())
                    index = i;
            verify(index >= 0, "The actual " + label + " preference offers the independently named choice " + wanted);
            preferencesSelector = box;
            choose(box, index);
            return box.currentText;
        }
        function currentPreference(label) {
            const box = preferenceColour(label), result = box.currentText;
            preferencesSelector = box;
            verify(SettingsProof.key(box, Qt.Key_Escape), "Actual Escape input closes the observed Preferences dialog");
            tryCompare(preferencesDialog, "visible", false, 1000, "Preferences closes before colour rendering observations");
            return result;
        }
        function test_preferences_four_colour_choices_data() {
            return [
                {
                    tag: "light",
                    dark: false
                },
                {
                    tag: "dark",
                    dark: true
                }
            ];
        }
        function test_preferences_four_colour_choices(data) {
            const scan = open("stacked", "rows");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            exposeStack();
            const pattern = createTemporaryObject(patternReferenceFactory, surface, {
                experiment: Session.project.currentExperiment,
                visible: false,
                shown: true
            });
            verify(pattern !== null, "The shared figure palette are observed through the actual Pattern drawing");
            function check(scheme) {
                pattern.visible = true;
                verify(waitForRendering(pattern), "The palette witness shows its paused Pattern chart before observing uploaded series colours");
                const series = Render.series(pattern), measured = series.find(item => item.objectName === "chart.series.meas"), bragg = series.find(item => item.objectName === "chart.series.bragg.0");
                verify(measured !== undefined && bragg !== undefined, "The colour-split witness reaches real measured and structure drawing series");
                const expectedMeasured = Approved.patternColours(SettingsProof, scheme, 3, data.dark)[1];
                const expectedStructure = Approved.activeColours(SettingsProof, scheme, data.dark)[2];
                tryVerify(() => String(measured.color).toLowerCase() === expectedMeasured && String(bragg.color).toLowerCase() === expectedStructure, 2000, "Pattern and Bragg series follow the same approved figure palette" + "; chosen=" + JSON.stringify({
                    palette: scheme,
                    shared: scheme
                }) + " expected=" + JSON.stringify({
                    measured: expectedMeasured,
                    bragg: expectedStructure
                }) + " observedAtPollStart=" + JSON.stringify({
                    measured: String(measured.color),
                    bragg: String(bragg.color)
                }));
                const report = Session.project.report;
                report.active = true;
                tryVerify(() => report.model.experiments?.length > 0, 3000,
                    "The live Report publishes its actual scan-template chart");
                const reportPattern = createTemporaryObject(patternReferenceFactory, surface, {
                    visible: true, shown: true, report, reportExperiment: report.model.experiments[0].id
                });
                verify(reportPattern !== null, "The report palette witness opens the real Report chart");
                reportPattern.colors.light = true;
                const reportColours = Approved.activeColours(SettingsProof, scheme, false);
                tryVerify(() => {
                    const series = Render.series(reportPattern);
                    return series.some(row => row.objectName === "chart.series.meas" &&
                        String(row.color).toLowerCase() === reportColours[0]) &&
                        series.some(row => row.objectName === "chart.series.bragg.0" &&
                        String(row.color).toLowerCase() === reportColours[2]);
                }, 3000, "The actual Report chart draws the scan template and its Bragg rows in the selected palette");
                reportPattern.destroy();
                pattern.visible = false;
            }
            const palettes = [["Main", "main"], ["Colour-blind safe", "colourBlindSafe"]];
            const paletteBox = preferenceColour("Palette");
            compare(Array.from({length: paletteBox.count}, (_, i) => paletteBox.textAt(i)),
                    palettes.map(pair => pair[0]), "The shared Palette menu contains exactly the two approved choices");
            for (const [label, scheme] of palettes) {
                choosePreference("Palette", label);
                check(scheme);
            }
            choosePreference("Map", "Inferno");
            compare(String(chart.stackedPalette), "colourBlindSafe", "Stacked uses the same palette as Pattern despite the separate Map choice");
            settledFrame(chart, "The selected palette reaches the Stacked drawing");
            const layer = named("layer"), axes = named("axes"), frame = logicalImage(chart);
            const colours = Approved.patternColours(SettingsProof, "colourBlindSafe", 3, data.dark);
            for (let row = 0; row < 3; ++row) {
                const y = stackedAt(row, 3, [0, 128, 255][row] / 255);
                const at = layer.mapToItem(chart, layer.width * .4, (axes.axisY.max - y) / (axes.axisY.max - axes.axisY.min) * layer.height);
                let hit = false;
                for (let dy = -2; dy <= 2; ++dy)
                    hit = hit || ink(frame.pixel(Math.round(at.x), Math.round(at.y) + dy), rgb(colours[row]), chart.colors.chartBackground);
                verify(hit, "Every Stacked line draws its independently approved preference colour in both themes");
            }
            const map = createTemporaryObject(factory, surface, {
                project: Session.project,
                mode: "map",
                shown: true
            });
            verify(map !== null && waitForRendering(map), "The independent Map preference reaches an actual completed image");
            compare(map.mapColours, "inferno", "The independent Map choice reaches the Map chart");
            compare(currentPreference("Palette"), "Colour-blind safe", "Changing Map colours preserves the shared palette");
            compare(currentPreference("Map"), "Inferno", "The Map preference retains the independently chosen map");
        }
        function test_preferences_map_shortcut_and_roster() {
            const scan = open("map");
            ready(scan);
            const roster = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/offered.json")).maps;
            compare(roster.length, 6, "The keep-all witness uses the owner's complete pinned candidate roster");
            const toolbar = named("toolbar.colourMap"), preference = preferenceColour("Map");
            const expectedTitles = roster.map(name => ApplicationInfo.scanColourTitle(name)).sort();
            for (const control of [toolbar, preference]) {
                const offered = [];
                for (let i = 0; i < control.count; ++i)
                    offered.push(control.textAt(i));
                verify(expectedTitles.every(title => offered.includes(title)), "All six independently frozen approved identities are offered in both Map preference and shortcut");
            }
            choosePreference("Map", "Inferno");
            compare(toolbar.currentText, "Inferno", "The actual Preferences Map choice immediately updates the toolbar shortcut");
            let viridis = -1;
            for (let i = 0; i < toolbar.count; ++i)
                if (toolbar.textAt(i).toLowerCase() === "viridis")
                    viridis = i;
            verify(viridis >= 0, "The shortcut retains the independent viridis map witness");
            choose(toolbar, viridis);
            compare(currentPreference("Map").toLowerCase(), "viridis", "Actual Map-toolbar input updates the very same preference in the reverse direction");
            verify(interpolationToggle(chart) !== undefined && named("toolbar.direction").count === 3, "Direction and stepped/smooth remain actual Map-toolbar controls beside the shared shortcut");
        }
        function test_preferences_four_choices_remembered() {
            const scan = open("stacked");
            ready(scan);
            choosePreference("Palette", "Colour-blind safe");
            choosePreference("Map", "Inferno");
            const location = Globals.Vars.settingsFile;
            tryVerify(() => SettingsProof.value(location, "Appearance", "colourScheme") === "colourBlindSafe" &&
                SettingsProof.value(location, "ScanViews", "mapColours") === "inferno", 2000,
                "Both choices reach their distinct saved settings before restarting");
            const fresh = SettingsProof.restart('import QtQuick; import edi.app; QtObject { property string figure:Preferences.colourScheme; property string map:Preferences.scanMapColours }');
            verify(!fresh.error, "A fresh production settings engine restores both saved colour preferences");
            compare([fresh.figure, fresh.map], ["colourBlindSafe", "inferno"], "The shared figure palette and Map remain independent across a fresh engine");
            preferencesDialog.close();
            preferencesDialog.destroy();
            preferencesDialog = null;
            compare(currentPreference("Palette"), "Colour-blind safe", "The reopened Palette selector displays the persisted palette");
            compare(currentPreference("Map"), "Inferno", "The reopened Map selector displays the persisted map");
        }
        Component {
            id: applicationFactory
            Main {
                width: Math.min(1500, SettingsProof.screen().width)
                height: Math.min(1000, SettingsProof.screen().height - 80)
                visible: true
            }
        }
        function fullyExposed(item) {
            for (let parent = item.parent; parent; parent = parent.parent) {
                if (!parent.clip)
                    continue;
                const bounds = item.mapToItem(parent, 0, 0, item.width, item.height);
                if (bounds.x < -1 || bounds.y < -1 || bounds.x + bounds.width > parent.width + 1 || bounds.y + bounds.height > parent.height + 1)
                    return false;
            }
            return true;
        }
        function showSharedScan(pageName, mode) {
            Ui.click(test, Probe, applicationWindow, "appBar.tab." + pageName);
            let page;
            tryVerify(() => {
                page = Render.descendants(Ui.page(applicationWindow)).find(item => item.pageName === pageName && item.current);
                return page !== undefined;
            }, 2000, "Actual application input opens the requested scan-view page");
            tryVerify(() => !Ui.moving(applicationWindow.contentItem), 2000, "The scan page finishes moving before tab input");
            verify(waitForPolish(applicationWindow), "The actual application lays out its scan-view tabs");
            applicationWindow.update();
            verify(waitForRendering(applicationWindow.contentItem), "The actual page has a completed frame before scan-tab input");
            if (pageName === "experiment") {
                const shownSections = Render.descendants(page).filter(item => item.visible && typeof item.title === "string");
                verify(!shownSections.some(item => item.title === "Differences from the template"), "The real Experiment page omits the retired template differences group");
            }
            const tab = Array.from(page.mainTabs).find(item => item.text === (mode === "map" ? "Map" : "Stacked"));
            verify(tab !== undefined && tab.enabled, "Experiment and Analysis both offer enabled Stacked/Map tabs for scans and every joint fit");
            // A page can start to slide a moment after it opens, so one still look is not the end of it.
            let still = 0;
            tryVerify(() => {
                still = Ui.moving(applicationWindow.contentItem) || !Ui.exposed(tab) ? 0 : still + 1;
                return still >= 5;
            }, 5000, "The page stays still and shows the tab before the click");
            if (!tab.checked)
                mouseClick(tab, tab.width / 2, tab.height / 2);
            tryCompare(tab, "checked", true, 1000, "Actual pointer input chooses the requested Stacked or Map tab");
            tryVerify(() => !Ui.moving(applicationWindow.contentItem), 2000, "The requested shared scan chart finishes its transition");
            const found = Render.descendants(page).filter(item => item.objectName === "scanView." + mode && item.visible && item.shown);
            compare(found.length, 1, "The shown page contains exactly one eligible actual scan chart");
            chart = found[0];
            tryVerify(() => fullyExposed(named("pointer")), 2000, "The shown scan plot finishes its SwipeView transition inside every actual clip before capture");
            tryCompare(Session.project.scanViews, "loaded", Session.project.scanViews.count, 8000, "Shared measured views finish their real asynchronous data reads");
            if (!Session.project.scanViews.nativeShared) {
                tryCompare(Session.project.scanViews, "dAvailable", true, 8000, "Unlike native quantities wait for every calculated bank d column before observing a shared physical plot; observedAtPollStart=" + JSON.stringify({
                    loaded: Session.project.scanViews.loaded,
                    count: Session.project.scanViews.count,
                    dAvailable: Session.project.scanViews.dAvailable,
                    dShown: Session.project.scanViews.dShown,
                    calculating: Session.project.calculating,
                    lastError: Session.project.lastError
                }));
                tryCompare(Session.project.scanViews, "dShown", true, 1000, "Mixed native axes are actually placed on their only common d quantity");
            }
            applicationWindow.update();
            verify(waitForRendering(chart), "The shown shared scan drawing reaches a completed actual frame");
            return chart;
        }
        function test_experiment_analysis_scan_sharing_data() {
            const rows = [];
            for (const project of ["scan", "tof", "cwl", "mixed"])
                for (const origin of ["experiment", "analysis"])
                    for (const mode of ["stacked", "map"])
                        rows.push({
                            tag: project + "-" + origin + "-" + mode,
                            project,
                            origin,
                            mode
                        });
            return rows;
        }
        function test_experiment_analysis_scan_sharing(data) {
            Preferences.resetToDefaults();
            Style.Colors.theme = Style.Colors.LightTheme;
            Preferences.patternYScale = "linear";
            Preferences.chartHighlightSelected = false;
            Preferences.scanMapColours = "viridis";
            const root = SettingsProof.copyProject(Probe.repoUrl(data.project === "scan" ? "tests/fixtures/scan_template/project" : ExampleRoots.fixed("pd-neut-tof_ferrite-austenite-beer_joint/project")));
            if (data.project === "scan")
                Input.prepare(SettingsProof, root, "bands");
            else
                Input.joint(SettingsProof, root, false, data.project);
            verify(Session.openProject(root), "Shared scan charts open real independently specified measured data before fitting: " + Session.lastError);
            verify(!Session.project.fit.running && Session.project.fit.scanFitted === 0, "The Experiment scan-view witness has performed no fit");
            applicationWindow = applicationFactory.createObject(null);
            verify(applicationWindow !== null && applicationWindow.visible, "The shared scan actor opens the actual application");
            if (data.project === "cwl" || data.project === "mixed") {
                // In this axis-sharing witness the chart needs room beside the sidebar for a drawn plot.
                applicationWindow.width = 1400;
                applicationWindow.height = 900;
            }
            applicationWindow.requestActivate();
            tryCompare(applicationWindow, "active", true, 2000, "Shared scan input reaches the active actual application window");
            const first = showSharedScan(data.origin, data.mode), scan = Session.project.scanViews;
            compare(scan.count, data.project === "scan" ? 3 : 2, "Before any fit the shared chart reads every independent measured dataset");
            const captureLayer = named("layer"), capture = Ui.windowRoot(applicationWindow), firstPixels = logicalImage(capture);
            function firstPixel(x, y) {
                const at = captureLayer.mapToItem(capture, x, y);
                return firstPixels.pixel(Math.round(at.x), Math.round(at.y));
            }
            verify(captureLayer.width > 100 && captureLayer.height > 100, "Before any fit the shared measured view has actual nonempty plot pixels");
            const colours = new Set();
            for (let x = 5; x < captureLayer.width - 5; x += 5)
                for (let y = 5; y < captureLayer.height - 5; y += 5)
                    colours.add(String(firstPixel(x, y)));
            verify(colours.size > 3, "Before any fit the actual plot contains measured map/curve ink rather than only an empty canvas");
            const expectedLine = rgb(Approved.patternColours(SettingsProof, "main", scan.count, false)[1]);
            const frozenMap = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json")).viridis.colours;
            const mapReferences = new Set([32, 96, 128, 192, 255].map(index => frozenMap[index].toLowerCase()));
            let measuredInk = false;
            for (let x = 2; x < captureLayer.width - 2 && !measuredInk; ++x)
                for (let y = 2; y < captureLayer.height - 2 && !measuredInk; ++y) {
                    const pixel = firstPixel(x, y);
                    measuredInk = data.mode === "stacked" ? ink(pixel, expectedLine, chart.colors.chartBackground) : mapReferences.has(String(pixel).toLowerCase());
                }
            verify(measuredInk, "Before any fit the actual scan view contains independently identified measured-data ink, beyond its grid and selected marker");
            for (const quantity of ["x", "y", "z"]) {
                const control = axisControl(quantity);
                if (control.enabled && control.count > 1)
                    choose(control, (control.currentIndex + 1) % control.count);
            }
            const palette = paletteSelector(data.mode);
            choose(palette, (palette.currentIndex + 1) % palette.count);
            const selectionPointer = named("pointer"), selectionAxes = named("axes");
            tryVerify(() => Math.abs(selectionAxes.axisX.min - scan.xMin) < 1e-9 &&
                Math.abs(selectionAxes.axisX.max - scan.xMax) < 1e-9 &&
                Math.abs(selectionAxes.axisY.min - (data.mode === "stacked" ? 0 : scan.rowMin)) < 1e-9 &&
                Math.abs(selectionAxes.axisY.max - (data.mode === "stacked" ? 1 : scan.rowMax)) < 1e-9,
                3000, "The selected axes reach the full measured range before pointer input");
            const selectCoordinate = data.mode === "stacked" ? stackedAt(1, scan.count, 0) : scan.rowOf(1);
            const selectY = (selectionAxes.axisY.max - selectCoordinate) / (selectionAxes.axisY.max - selectionAxes.axisY.min) * selectionPointer.height;
            const quietD = 1.3;
            const quietX = scan.xAxis === "q" ? 2 * Math.PI / quietD : quietD;
            const jointX = (quietX - selectionAxes.axisX.min) / (selectionAxes.axisX.max - selectionAxes.axisX.min);
            const clickX = data.mode === "stacked" ? (data.project === "scan" ? (scan.dShown ? .995 : .005) : jointX) : .4;
            verify(clickX > 0 && clickX < 1, "The selected dataset's quiet measured coordinate lies inside the actual plot");
            mouseClick(selectionPointer, selectionPointer.width * clickX,
                       Math.max(2, Math.min(selectionPointer.height - 2, selectY)));
            tryCompare(Session.project, "currentExperimentIndex", 1, 1000, "Real scan-view input selects a non-default measured dataset before changing pages; coordinate=" + selectCoordinate + " readIndex=" + Session.project.currentExperimentIndex);
            const pointer = named("pointer"), axes = named("axes");
            const full = [axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max];
            mouseDrag(pointer, pointer.width * .2, pointer.height * .2, pointer.width * .6, pointer.height * .6, Qt.LeftButton);
            tryVerify(() => chart.zoomX.length === 2 && chart.zoomY.length === 2 &&
                [axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max].every((value, i) =>
                    Math.abs(value - [...chart.zoomX, ...chart.zoomY][i]) < 1e-9),
                3000, "The actual box zoom finishes before its ranges are compared across pages");
            let ranges = [axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max];
            const controls = Render.descendants(chart).filter(item => item.visible && typeof item.currentIndex === "number" && String(item.objectName).includes("toolbar"));
            const types = controls.map(item => [item.objectName, item.currentIndex]);
            const row = Session.project.currentExperimentIndex;
            selectionLabel(row);
            const next = data.origin === "experiment" ? "analysis" : "experiment";
            for (const pageName of [next, data.origin, next]) {
                const shown = showSharedScan(pageName, data.mode), actual = named("axes");
                tryVerify(() => shown.zoomX.length === 2 && shown.zoomY.length === 2 &&
                    [...shown.zoomX, ...shown.zoomY].every((value, i) => Math.abs(value - ranges[i]) < 1e-9) &&
                    [actual.axisX.min, actual.axisX.max, actual.axisY.min, actual.axisY.max]
                        .every((value, i) => Math.abs(value - ranges[i]) < 1e-9), 3000,
                    "The rendered ranges settle to the same user zoom across both pages");
                for (const [name, index] of types)
                    compare(findChild(shown, name).currentIndex, index, "Every shared scan axis/palette control follows the same user state across pages");
                compare(Session.project.currentExperimentIndex, row, "The same selected measured dataset remains current across both scan-view pages");
                const retained = Render.descendants(applicationWindow.contentItem).filter(item => item.objectName === "scanView." + data.mode);
                compare(retained.filter(item => item.visible && item.shown).length, 1, "The shared-object or authorized retained-chart fallback has exactly one eligible shown view");
                selectionLabel(row);
                const p = named("pointer");
                mouseClick(p, p.width * .5, p.height * .5, Qt.RightButton);
                tryVerify(() => !chart.zoomX.length && !chart.zoomY.length &&
                    [actual.axisX.min, actual.axisX.max, actual.axisY.min, actual.axisY.max].every((value, i) =>
                        Math.abs(value - full[i]) < 1e-9), 3000,
                    "The reset restores the full axis ranges before the next pixel drag");
                settledFrame(chart, "Reset finishes the axis label layout before the next pixel drag");
                const native = [actual.axisX.min, actual.axisX.max, actual.axisY.min, actual.axisY.max];
                const origin = p.mapToItem(p.Window.window.contentItem, 0, 0);
                const start = [Math.round(origin.x + p.width * .2) - origin.x, Math.round(origin.y + p.height * .2) - origin.y];
                const end = [Math.round(origin.x + p.width * .8) - origin.x, Math.round(origin.y + p.height * .8) - origin.y];
                const wanted = [native[0] + start[0] / p.width * (native[1] - native[0]), native[0] + end[0] / p.width * (native[1] - native[0]), native[3] - end[1] / p.height * (native[3] - native[2]), native[3] - start[1] / p.height * (native[3] - native[2])];
                mouseDrag(p, start[0], start[1], end[0] - start[0], end[1] - start[1], Qt.LeftButton);
                tryVerify(() => [actual.axisX.min, actual.axisX.max, actual.axisY.min, actual.axisY.max]
                    .every((value, i) => Math.abs(value - wanted[i]) <= Math.abs(native[i % 2 ? 1 : 0]) * 1e-10 + 1e-9),
                    3000, "Both pages accept reset and re-zoom to the independently computed pixel-drag ranges");
                ranges = [actual.axisX.min, actual.axisX.max, actual.axisY.min, actual.axisY.max];
            }
        }
        function test_chart_colour_selector_location() {
            const scan = open("stacked");
            ready(scan);
            chart.destroy();
            chart = null;
            applicationWindow = applicationFactory.createObject(null);
            verify(applicationWindow !== null, "Colour-control placement is checked in the actual application");
            applicationWindow.requestActivate();
            tryCompare(applicationWindow, "active", true, 2000, "The actual application receives colour-control placement navigation");
            for (const pageName of ["structure", "experiment", "analysis"]) {
                Ui.click(test, Probe, applicationWindow, "appBar.tab." + pageName);
                tryVerify(() => !Ui.moving(applicationWindow.contentItem), 2000, "Actual page navigation finishes before observing its colour controls");
                const page = Render.descendants(applicationWindow.contentItem).find(item => item.pageName === pageName && item.current);
                verify(page !== undefined, "Every colour-consuming page is reached in the actual application");
                for (const text of (pageName === "structure" ? ["Structure", "Pattern"] : ["Pattern"])) {
                    const tab = Array.from(page.mainTabs).find(item => item.text === text);
                    verify(tab !== undefined && tab.enabled, "Colour placement reaches the actual Structure and Pattern tabs, rather than a retained scan tab");
                    tryVerify(() => fullyExposed(tab) && Ui.clickPoint(tab) !== null, 2000, "The intended colour-view tab finishes its page transition inside every actual input clip");
                    if (!tab.checked)
                        Ui.click(test, Probe, applicationWindow, tab.objectName);
                    tryCompare(tab, "checked", true, 1000, "Real input opens the intended colour-consuming view");
                    tryVerify(() => !Ui.moving(page), 2000, "The intended colour view finishes moving before its toolbar census");
                    const controls = Render.descendants(page).filter(item => Ui.rendered(item) && typeof item.textAt === "function" && String(item.objectName).includes("toolbar"));
                    const colours = controls.filter(item => item.objectName !== "structure.toolbar.colors" && /colour|color|palette/i.test(String(item.objectName) + " " + item.toolTip));
                    compare(colours.length, 0, "Categorical palette choices leave the Pattern and Structure toolbars while the independent element scheme stays");
                }
            }
            for (const pageName of ["experiment", "analysis"])
                for (const mode of ["stacked", "map"]) {
                    const target = showSharedScan(pageName, mode);
                    const controls = Render.descendants(target).filter(item => item.visible && typeof item.textAt === "function" && /colour|color|palette/i.test(String(item.objectName) + " " + item.toolTip));
                    compare(controls.length, mode === "map" ? 1 : 0, "Only the Map toolbar retains its one shared colour-map shortcut on both pages");
                }
        }
        function test_stacked_tick_labels_cover_rows_only_data() {
            const rows = [];
            for (const byIndex of [false, true])
                for (const dark of [false, true])
                    rows.push({
                        tag: (byIndex ? "index" : "value") + (dark ? "-dark" : "-light"),
                        byIndex,
                        dark
                    });
            return rows;
        }
        function experimentIcons(root) {
            const glyph = Style.Fonts.icon("ed:experiment");
            return Render.texts(root).filter(item => item.text === glyph.text && item.font.family === glyph.family);
        }
        function rowLabels() {
            const prefix = "scanView." + chart.mode + ".rowLabel.";
            const labels = [];
            for (const row of Render.descendants(chart)) {
                if (!row.objectName.startsWith(prefix) || !Ui.rendered(row))
                    continue;
                const icons = experimentIcons(row);
                for (const item of Render.texts(row))
                    if (!icons.includes(item) && Ui.rendered(item))
                        labels.push(item);
            }
            return labels;
        }
        function labelFor(labels, expected) {
            return labels.filter(item => typeof expected === "number" ? /^[-+0-9.]+\s*K$/.test(item.text.trim()) && Math.abs(parseFloat(item.text) - expected) < 1e-9 : item.text === expected);
        }
        function checkRows(expected, coordinates, dark) {
            const axes = named("axes"), layer = named("layer"), labels = rowLabels(), origin = layer.mapToItem(chart, 0, 0);
            compare(axes.axisY.visible, false, "Labelled rows hide the whole y axis so it reserves no numeric-scale gutter");
            compare(labels.length, expected.length, "Sparse rows show exactly one icon-and-name label for each independent dataset");
            const colours = Approved.patternColours(SettingsProof, Preferences.colourScheme, expected.length, dark);
            for (let i = 0; i < expected.length; ++i) {
                const matches = labelFor(labels, expected[i]);
                compare(matches.length, 1, "Every row uses its independent file, datablock or scan value with unit");
                const label = matches[0], right = label.mapToItem(chart, label.width, chart.mode === "stacked" ? label.height : label.height / 2);
                verify(right.x < origin.x && label.mapToItem(chart, 0, 0).x >= 0, "The complete row label lies left of the plot and inside the chart");
                const coordinate = chart.mode === "stacked" ? stackedAt(i, expected.length, 0) : coordinates[i];
                const wanted = origin.y + (axes.axisY.max - coordinate) / (axes.axisY.max - axes.axisY.min) * layer.height;
                verify(Math.abs(right.y - wanted) <= 1, "A Stacked label's bottom sits on its independent baseline; a Map label stays centred on its row");
                tryCompare(label, "color", chart.mode === "map" && i === Session.project.currentExperimentIndex && !Preferences.chartHighlightSelected ? Style.Colors.themeAccent : rgb(colours[i]), 2000, "Every row label settles to its independently approved dataset colour or selected accent");
                let parent = label.parent;
                while (parent && parent.segments === undefined)
                    parent = parent.parent;
                const icons = experimentIcons(parent);
                compare(icons.length, 1, "Every labelled row draws its experiment icon");
                compare(icons[0].color, Session.project.scan ? Style.Colors.blue : rgb(colours[i]), "Scan file flasks share the theme blue and joint dataset flasks keep their own pattern colour");
                verify(icons[0].mapToItem(chart, icons[0].width, 0).x <= label.mapToItem(chart, 0, 0).x, "The experiment icon precedes the name outside the y axis");
            }
        }
        function test_stacked_tick_labels_cover_rows_only(data) {
            const scan = open("stacked");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            const selector = axisControl("y"), expected = data.byIndex ? ["all594687.dat", "all594791.dat", "all594842.dat"] : [100, 250, 700];
            choose(selector, data.byIndex ? 1 : 0);
            compare(selector.displayText, data.byIndex ? "y: File" : "y: Temperature (K)", "The order selector names files or the extracted quantity, never a file-index scale");
            checkRows(expected, data.byIndex ? [0, 1, 2] : [100, 250, 700], data.dark);
        }
        function test_row_order_and_map_bands_data() {
            const cases = [];
            for (const mode of ["stacked", "map"])
                for (const kind of ["file", "datablock"])
                    for (const dark of [false, true])
                        cases.push({
                            tag: mode + "-" + kind + (dark ? "-dark" : "-light"),
                            mode,
                            kind,
                            dark
                        });
            return cases;
        }
        function test_row_order_and_map_bands(data) {
            let scan;
            if (data.kind === "datablock") {
                openJoint();
                chart = factory.createObject(surface, {
                    project: Session.project,
                    mode: data.mode
                });
                scan = Session.project.scanViews;
            } else
                scan = open(data.mode);
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            const selector = axisControl("y"), expected = data.kind === "file" ? ["all594687.dat", "all594791.dat", "all594842.dat"] : ["expt_n2", "expt_s2"];
            let index = -1;
            for (let i = 0; i < selector.count; ++i)
                if (selector.textAt(i) === (data.kind === "file" ? "File" : "Datablock"))
                    index = i;
            verify(index >= 0, "The actual row selector offers file or datablock according to the independent datasets' names");
            if (selector.count > 1)
                choose(selector, index);
            else
                compare(selector.currentIndex, index, "A joint fit displays its sole datablock ordering without requiring a disabled selector to open");
            compare(selector.displayText, data.kind === "file" ? "y: File" : "y: Datablock", "The selected row ordering uses its short owner-requested caption");
            checkRows(expected, expected.map((_, i) => i), data.dark);
            if (data.mode === "map") {
                const bounds = expected.map((_, i) => [scan.rowLowEdge(i), scan.rowHighEdge(i)]);
                for (let i = 0; i < bounds.length; ++i) {
                    fuzzyCompare(bounds[i][0], i - .5, 1e-9, "Each named Map band begins at the independent half-index edge");
                    fuzzyCompare(bounds[i][1], i + .5, 1e-9, "Each named Map band has equal unit height irrespective of temperature spacing");
                }
            }
        }
        function test_evolution_agreement_percent_and_dimensionless_chi_square() {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/report_evolution/project"));
            const rows = SettingsProof.text(root, "analysis/results.csv").trim().split(/\r?\n/);
            compare(rows.length, 4, "The edited result table has three separate scan points");
            const stored = [0.162, 0.281, 1e299];
            const chi = [1.25, 2.5, 3.75];
            const column = "fit_result.r_wp";
            rows[0] += "," + column;
            for (let i = 0; i < stored.length; ++i) {
                const cells = rows[i + 1].split(",");
                cells[1] = chi[i];
                rows[i + 1] = cells.join(",") + "," + stored[i];
            }
            const csv = rows.join("\n") + "\n";
            verify(SettingsProof.write(root, "analysis/results.csv", csv),
                   "The saved scan contains independent agreement fractions and chi-square values");
            const analysis = SettingsProof.text(root, "analysis/analysis.edi");
            const shared = "bank.background.P1.intensity";
            verify(rows[0].split(",").includes(shared), "The authored CSV includes the parameter that will be excluded from Evolution");
            verify(SettingsProof.write(root, "analysis/analysis.edi",
                analysis.replace("_fitting_mode.type sequential", "_fitting_mode.type joint") +
                "\nloop_\n_parametric_fit_shared.parameter_unique_name\n" + shared + "\n"),
                "The private fitted scan declares a series-shared parameter");
            verify(Session.openProject(root), "The saved fitted scan opens through the real app");
            chart = evolutionFactory.createObject(surface, {
                project: Session.project,
                width: Math.min(1100, surface.Window.window.width),
                height: Math.min(760, surface.Window.window.height)
            });
            verify(chart !== null, "The production Evolution chart opens");
            const scope = findChild(chart, "evolution.toolbar.scope");
            const experiments = findChild(chart, "evolution.toolbar.bank");
            verify(scope && experiments, "Evolution retains the two experiment scope controls");
            compare(scope.entries, ["All experiments", "One experiment"], "Evolution names the two experiment parameter scopes");
            compare(experiments.plain[0], "All experiments", "The experiment filter names its all-experiments choice");
            for (const name of ["evolution.toolbar.compare", "evolution.rightTitle", "evolution.toolbar.map", "evolution.toolbar.banks"])
                verify(findChild(chart, name) === null, "Evolution omits the retired control " + name);
            const evolution = Session.project.evolution;
            evolution.xMode = 0;
            Session.project.currentExperimentIndex = 0;
            const layer = findChild(chart, "evolution.points");
            verify(layer !== null, "The actual Evolution points layer is displayed");
            function select(name) {
                let index = -1;
                tryVerify(() => {
                    for (let i = 0; i < evolution.parameters.count; ++i) {
                        if (evolution.parameters.text(i, "name") === name)
                            index = i;
                    }
                    return index >= 0;
                }, 3000, "Evolution offers the recorded column " + name);
                evolution.currentParameter = index;
                tryCompare(evolution, "yTitle", name, 3000, "The requested recorded column is drawn");
            }
            select("bank.background.P2.intensity");
            verify(!Array.from({length: evolution.parameters.count}, (_, i) => evolution.parameters.text(i, "name")).includes(shared),
                "A series-shared result is absent from Evolution while its local neighbour remains available");
            select(column);
            verify(evolution.yLabel.includes("%"), "The agreement axis identifies its percent unit");
            tryCompare(layer, "count", 2, 3000, "The unplottable agreement value is excluded");
            for (let i = 0; i < 2; ++i) {
                const x = evolution.datasetX(i);
                compare(evolution.datasetAt(x, stored[i] * 100, 0.01, 0.001), i,
                        "Evolution plots each agreement fraction multiplied by one hundred");
                compare(evolution.datasetAt(x, stored[i], 0.01, 0.001), -1,
                        "No marker appears at the unconverted fraction");
            }
            select("fit_result.reduced_chi_square");
            verify(!evolution.yLabel.includes("%"), "The chi-square label is dimensionless");
            tryCompare(layer, "count", 3, 3000, "All three finite chi-square values are displayed");
            for (let i = 0; i < chi.length; ++i)
                compare(evolution.datasetAt(evolution.datasetX(i), chi[i], 0.01, 0.001), i,
                        "Chi-square keeps its recorded value");
            compare(SettingsProof.text(root, "analysis/results.csv"), csv,
                    "Presenting percent never changes the stored agreement fractions");
        }
        function test_evolution_error_bars_and_range_survive_reload() {
            Style.Colors.theme = Style.Colors.LightTheme;
            const fixturePath = "tests/fixtures/report_evolution/project";
            const resultPath = "analysis/results.csv";
            const fixture = Probe.repoUrl(fixturePath);
            const root = SettingsProof.copyProject(fixture);
            verify(String(root).startsWith("file:///"),
                   "Evolution copies the committed result fixture: " + fixturePath + "/" + resultPath +
                   "; source=" + fixture + "; private root=" + root);
            const rows = SettingsProof.text(root, resultPath).trim().split(/\r?\n/);
            const header = rows[0].split(",");
            const valueColumn = header.indexOf("bank.background.P1.intensity");
            const suColumn = header.indexOf("bank.background.P1.intensity.uncertainty");
            verify(rows.length === 4 && valueColumn >= 0 && suColumn >= 0,
                   "The saved scan has three fitted rows and the named value and s.u. columns");
            const values = [2, 4, 8];
            for (let i = 0; i < values.length; ++i) {
                const cells = rows[i + 1].split(",");
                cells[valueColumn] = values[i];
                cells[suColumn] = i === 1 ? 1000 : 0.1;
                rows[i + 1] = cells.join(",");
            }
            verify(SettingsProof.write(root, resultPath, rows.join("\n") + "\n"),
                   "The private scan has independent values and one plus-or-minus 1000 uncertainty");

            let layer, axes, bars, range;
            function openChart() {
                verify(Session.openProject(root), "The saved fitted scan opens in the real app");
                chart = evolutionFactory.createObject(surface, {
                    project: Session.project,
                    width: Math.min(1100, surface.Window.window.width),
                    height: Math.min(760, surface.Window.window.height)
                });
                verify(chart !== null, "The production Evolution chart opens");
                const evolution = Session.project.evolution;
                verify(evolution.xModes.length > 1, "The witness offers the recorded temperature x axis");
                evolution.xMode = 0;
                Session.project.currentExperimentIndex = 0;
                tryCompare(evolution, "yTitle", "bank.background.P1.intensity", 3000,
                           "Evolution shows the independently authored parameter column");
                layer = findChild(chart, "evolution.points");
                axes = findChild(chart, "evolution.view");
                verify(layer && axes, "Evolution exposes the actual points layer and plotted axes");
                tryCompare(layer, "count", 3, 3000, "Evolution renders the three fitted points");
                chart.Window.window.update();
                verify(waitForRendering(chart), "The fitted points and toolbar reach a rendered frame");
                const toggles = Render.descendants(chart).filter(item => item.visible && typeof item.checked === "boolean");
                bars = toggles.find(item => item.objectName === "evolution.toolbar.errorBars");
                range = toggles.find(item => item.objectName === "evolution.toolbar.range");
            }
            function valuesOnly() {
                return axes.axisY.min <= 2 && axes.axisY.max >= 8 &&
                       axes.axisY.min >= -4 && axes.axisY.max <= 14;
            }
            function valuesAndBars() {
                return axes.axisY.min <= -996 && axes.axisY.max >= 1004;
            }
            function hasInk(value) {
                chart.Window.window.update();
                verify(waitForRendering(chart), "The Evolution drawing is updated before inspecting its pixels");
                const image = logicalImage(chart);
                const plotX = (311.75 - layer.xMin) / (layer.xMax - layer.xMin) * layer.width;
                const plotY = (layer.yMax - value) / (layer.yMax - layer.yMin) * layer.height;
                const sample = layer.mapToItem(chart, plotX, plotY);
                const x = Math.round(sample.x), y = Math.round(sample.y);
                verify(plotX > 2 && plotX < layer.width - 3 && plotY > 2 && plotY < layer.height - 3,
                       "The independent marker or bar sample is inside the rendered layer");
                for (let dy = -1; dy <= 1; ++dy)
                    for (let dx = -2; dx <= 2; ++dx) {
                        const pixel = image.pixel(x + dx, y + dy);
                        const color = layer.color;
                        if (pixel.a > .4 && Math.abs(pixel.r - color.r) < .08 &&
                            Math.abs(pixel.g - color.g) < .08 && Math.abs(pixel.b - color.b) < .08)
                            return true;
                    }
                return false;
            }
            function toggle(control, label) {
                const point = Ui.clickPoint(control);
                verify(control.enabled && point !== null, "The " + label + " toggle accepts real pointer input");
                const checked = control.checked;
                mouseClick(control, point.x, point.y);
                tryCompare(control, "checked", !checked, 2000, "The " + label + " toggle changes state");
            }

            openChart();
            const defaultBarSample = valuesAndBars() ? 500 : 6;
            const missing = [];
            if (!bars) missing.push("Error bars control missing");
            if (!range) missing.push("Range control missing");
            if (!valuesOnly()) missing.push("default y range [" + axes.axisY.min + ", " + axes.axisY.max + "]");
            compare(missing.length, 0, "Evolution offers both toggles and defaults to values only: " + missing.join("; "));
            tryVerify(() => hasInk(defaultBarSample), 3000,
                      "The default error bar is drawn at the independent in-range sample");
            toggle(range, "Range");
            tryVerify(valuesAndBars, 2000, "Values plus s.u. covers both ends of the 1000-unit bar");
            tryVerify(() => hasInk(500), 3000, "The expanded y range shows the bar well beyond all three fitted values");
            toggle(bars, "Error bars");
            tryVerify(() => valuesAndBars() && !hasInk(500) && hasInk(4), 3000,
                      "Hiding bars keeps the chosen range and the point marker while removing bar ink");

            Ui.saveProject(this, Session, "The expanded range and hidden error bars save with the project");
            chart.destroy();
            chart = null;
            Session.closeProject();
            openChart();
            verify(bars && range, "Both toolbar toggles are available after reopening the saved project");
            compare(bars.checked, false, "Hidden error bars survive save and reload");
            compare(range.checked, true, "The uncertainty-inclusive range survives save and reload");
            tryVerify(() => valuesAndBars() && !hasInk(500) && hasInk(4), 3000,
                      "The expanded range and hidden bars both survive save and reload");
            toggle(bars, "Error bars");
            tryVerify(() => hasInk(500), 3000, "Showing error bars again restores their actual drawing");
            toggle(range, "Range");
            tryVerify(valuesOnly, 2000, "Values only restores the fitted values' y range");
            tryVerify(() => hasInk(6), 3000, "The long error bar remains visible inside the clipped values-only plot");
            chart.destroy();
            chart = null;
            Session.closeProject();
            const runningRoot = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-cwl_cosio-d20_scan-213f"));
            verify(Session.openProject(runningRoot), "The real 213-file scan supplies a running-fit interval");
            chart = evolutionFactory.createObject(surface, {project: Session.project,
                width: Math.min(1100, surface.Window.window.width), height: Math.min(760, surface.Window.window.height)});
            const liveBars = findChild(chart, "evolution.toolbar.errorBars");
            const liveRange = findChild(chart, "evolution.toolbar.range");
            verify(liveBars && liveRange, "Both live-fit controls belong to the actual Evolution chart");
            Session.project.fit.start();
            tryCompare(Session.project.fit, "running", true, 3000, "The actual scan starts before changing chart settings");
            verify(liveBars.enabled && liveRange.enabled, "Both Evolution toggles remain enabled during a real fit");
            toggle(liveBars, "Live Error bars");
            compare(Session.project.evolutionErrorBars, liveBars.checked,
                    "The live error-bar click changes the project view setting immediately");
            toggle(liveRange, "Live Range");
            compare(Session.project.evolutionRangeWithSu, liveRange.checked,
                    "The live range click changes the project view setting immediately");
            verify(Session.project.fit.running, "The view changes are complete while the scan is still running");
            Session.project.fit.cancel();
            tryCompare(Session.project.fit, "running", false, 15000, "The real scan stops cleanly after the live-control checks");
            chart.destroy();
            chart = null;
            Session.closeProject();
            // A saved result without a dataset's name is the project's own, and no dataset shows it (ADR-0154).
            const templateRoot = SettingsProof.copyProject(fixture);
            const analysisPath = "analysis/analysis.edi";
            const unnamed = "\n_fit_result.message done\n";
            const analysis = SettingsProof.text(templateRoot, analysisPath);
            verify(SettingsProof.write(templateRoot, resultPath, ""),
                   "The fitted-template witness has no scan result rows");
            verify(analysis.includes(unnamed), "The saved result of the fixture names no dataset");
            verify(Session.openProject(templateRoot), "A template with an unnamed result opens before any scan has run");
            chart = evolutionFactory.createObject(surface, {project: Session.project, width: 800, height: 600});
            Session.project.evolution.xMode = 1;
            tryVerify(() => !Session.project.calculating && Ui.rendered(chart), 5000, "The page without a named result settles");
            compare(findChild(chart, "evolution.points").count, 0, "A result that names no dataset gives no point");
            chart.destroy();
            chart = null;
            Session.closeProject();
            verify(SettingsProof.write(templateRoot, analysisPath,
                                       analysis.replace(unnamed, "\n_fit_result.scope single\n_fit_result.message 'done (point1.dat)'\n")),
                   "The same result now names the template's dataset");
            verify(Session.openProject(templateRoot), "A template with a named result opens before any scan has run");
            chart = evolutionFactory.createObject(surface, {project: Session.project,
                width: Math.min(1100, surface.Window.window.width), height: Math.min(760, surface.Window.window.height)});
            const templateLayer = findChild(chart, "evolution.points");
            const templateAxes = findChild(chart, "evolution.view");
            const evolution = Session.project.evolution;
            function observedAxes() {
                return fixturePath + "/" + resultPath + "; private template=" + templateRoot +
                    "; x=[" + templateAxes.axisX.min + ", " + templateAxes.axisX.max +
                    "]; y=[" + templateAxes.axisY.min + ", " + templateAxes.axisY.max +
                    "]; x mode=" + evolution.xMode + "; y column=" + evolution.yTitle;
            }
            evolution.xMode = 1;
            tryCompare(templateLayer, "count", 1, 3000,
                       "A single fit that names the template's dataset gives its one point without results.csv");
            compare(evolution.yTitle, "bank.background.P1.intensity",
                    "The fitted-template point uses the independently held P1 parameter");
            verify(templateAxes.axisX.min <= 1 && templateAxes.axisX.max >= 1 &&
                   templateAxes.axisY.min <= 4 && templateAxes.axisY.max >= 4,
                   "File-index axes contain the independent template coordinate (1,4): " + observedAxes());
            evolution.xMode = 0;
            tryVerify(() => templateLayer.count === 1 &&
                      templateAxes.axisX.min <= 293.15 && templateAxes.axisX.max >= 293.15 &&
                      templateAxes.axisY.min <= 4 && templateAxes.axisY.max >= 4, 3000,
                      "The fitted-template point and its axes settle at TEMP 293.15 and the held P1 value 4");
            chart.destroy();
            chart = null;
            Session.closeProject();
        }

        function test_scan_axis_fonts_data() {
            return test_owner_indicator_data();
        }
        function test_scan_axis_fonts(data) {
            if (data.mode === "evolution") {
                const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/report_evolution/project"));
                verify(Session.openProject(root), "Evolution font comparison uses a real saved fitted scan");
                chart = evolutionFactory.createObject(surface, {
                    project: Session.project
                });
                tryVerify(() => chart.fitted, 3000, "Evolution has real numeric axis content before its font comparison");
            } else {
                const scan = open(data.mode);
                ready(scan);
            }
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            const pattern = createTemporaryObject(patternReferenceFactory, surface, {
                experiment: Session.project.currentExperiment,
                shown: true
            });
            verify(pattern !== null && waitForRendering(chart), "Actual Pattern and scan chart font objects are ready");
            const reference = findChild(pattern, "chart.view.main"), title = findChild(pattern, "chart.title.x"), axes = findChild(chart, data.mode === "evolution" ? "evolution.view" : "scanView." + data.mode + ".axes");
            verify(reference !== null && title !== null && axes !== null, "Font equality compares the actual chart axes and title, not hardcoded point sizes");
            function equal(actual, wanted) {
                compare(actual.family, wanted.family, "Every scan axis uses the Pattern axis font family");
                fuzzyCompare(actual.pixelSize, wanted.pixelSize, .01, "Every scan tick, title and key uses the Pattern axis font size");
                compare(actual.weight, wanted.weight, "Every scan axis uses the Pattern axis font weight");
            }
            equal(axes.theme.labelFont, reference.theme.labelFont);
            const prefix = data.mode === "evolution" ? "evolution" : "scanView." + data.mode;
            for (const axis of ["x", "y"]) {
                const item = findChild(chart, prefix + ".title." + axis);
                verify(item !== null, "Each actual scan axis has its rendered title for comparison");
                equal(item.font, title.font);
            }
            for (const item of Render.texts(axes))
                equal(item.font, reference.theme.labelFont);
            if (data.mode === "map")
                for (const end of ["min", "max"])
                    equal(named("colourBar." + end).font, reference.theme.labelFont);
        }
        function test_map_numeric_dataset_ticks_data() {
            return [
                {
                    tag: "light",
                    dark: false
                },
                {
                    tag: "dark",
                    dark: true
                }
            ];
        }
        function test_map_numeric_dataset_ticks(data) {
            const scan = open("map");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            choose(axisControl("y"), 0);
            const axes = named("axes");
            verify(axes.axisY.visible && axes.axisY.labelsVisible, "The Map retains a numeric axis when rows use physical scan values");
            checkDatasetTicks([100, 250, 700], Approved.patternColours(SettingsProof, "main", 3, data.dark));
        }
        function checkDatasetTicks(rows, colours, all = false) {
            const layer = named("layer"), axes = named("axes"), ticks = named("rowTicks"), origin = layer.mapToItem(chart, 0, 0);
            verify(ticks.visible && ticks.scanLayer === layer, "The named combined tick item draws the shown scan layer's dataset ticks");
            const at = ticks.mapToItem(chart, 0, 0);
            fuzzyCompare(at.x - origin.x - layer.width, 1, .01, "Dataset ticks stay one logical pixel right of the plot");
            fuzzyCompare(at.y, origin.y, .01, "The combined tick strip starts at the actual plot top");
            fuzzyCompare(ticks.height, layer.height, .01, "The combined tick strip spans the actual plot height");
            const expected = rows.map((value, i) => ({
                        value: chart.mode === "stacked" ? stackedAt(i, rows.length, 0) : value,
                        i
                    })).filter(row => row.value >= axes.axisY.min && row.value <= axes.axisY.max);
            if (all)
                compare(expected.length, rows.length, "The shown range holds every dataset's tick");
            const frame = logicalImage(chart), expectedPixels = new Map();
            for (const row of expected) {
                const y = Math.max(0, Math.min(Math.floor(layer.height) - 1, Math.floor((axes.axisY.max - row.value) / (axes.axisY.max - axes.axisY.min) * layer.height)));
                // At subpixel spacing later rows legitimately paint over earlier ticks.
                expectedPixels.set(y, row.i);
            }
            for (const [y, index] of expectedPixels) {
                const pixel = frame.pixel(Math.floor(at.x + ticks.width / 2), Math.floor(at.y + y));
                verify(["r", "g", "b"].every(c => Math.abs(pixel[c] - rgb(colours[index])[c]) <= 2 / 255), "Each visible tick has actual independent dataset colour at its closed-form baseline; row=" + index + " y=" + y + " pixel=" + pixel + " expected=" + colours[index]);
            }
            for (let y = 0; y < Math.floor(layer.height); ++y)
                if (![...expectedPixels.keys()].some(at => Math.abs(at - y) <= 1)) {
                    const pixel = frame.pixel(Math.floor(at.x + ticks.width / 2), Math.floor(at.y + y));
                    compare(String(pixel), String(chart.colors.chartBackground), "The tick strip contains no extra row ticks outside independently expected raster positions");
                }
        }
        function test_dataset_ticks_all_y_modes_data() {
            const cases = [];
            for (const mode of ["stacked", "map"])
                for (const kind of ["value", "file", "datablock"])
                    for (const dark of [false, true])
                        cases.push({
                            tag: mode + "-" + kind + (dark ? "-dark" : "-light"),
                            mode,
                            kind,
                            dark
                        });
            return cases;
        }
        function test_dataset_ticks_all_y_modes(data) {
            let scan;
            if (data.kind === "datablock") {
                openJoint();
                chart = factory.createObject(surface, {
                    project: Session.project,
                    mode: data.mode
                });
                scan = Session.project.scanViews;
            } else
                scan = open(data.mode);
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            Approved.setScheme(Preferences, "main");
            ready(scan);
            const selector = axisControl("y");
            if (selector.count > 1)
                choose(selector, data.kind === "value" ? 0 : selector.count - 1);
            else
                compare(selector.currentIndex, 0, "A joint fit starts in its sole datablock ordering");
            const rows = data.kind === "value" ? [100, 250, 700] : data.kind === "file" ? [0, 1, 2] : [0, 1];
            compare(named("axes").axisY.visible, data.mode === "map" && data.kind === "value", "Only a Map ordered by physical values keeps the numeric y axis");
            for (const palette of Approved.activeSchemes) {
                Approved.setScheme(Preferences, palette);
                surface.Window.window.update();
                verify(waitForRendering(chart), "The shared figure palette redraws ticks on both scan views");
                checkDatasetTicks(rows, Approved.patternColours(SettingsProof, palette, rows.length, data.dark));
            }
            const pointer = named("pointer");
            mouseDrag(pointer, pointer.width * .2, pointer.height * .15, pointer.width * .6, pointer.height * .7, Qt.LeftButton);
            verify(waitForRendering(chart), "Actual zoom redraws dataset ticks at their new row coordinates");
            const colours = Approved.patternColours(SettingsProof, Preferences.colourScheme, rows.length, data.dark);
            checkDatasetTicks(rows, colours);
            // Put the first and last ticks exactly at the viewport boundaries, each view on its own scale.
            const last = rows.length - 1;
            const ends = data.mode === "stacked" ? [stackedAt(0, rows.length, 0), stackedAt(last, rows.length, 0)] : [rows[0], rows[last]];
            chart.zoomY = ends;
            const rowsAxis = named("axes").axisY;
            tryVerify(() => rowsAxis.min === ends[0] && rowsAxis.max === ends[1], 3000, "The axis arrives at the first and last ticks");
            surface.Window.window.update();
            verify(waitForRendering(chart), "The boundary viewport has a completed frame");
            checkDatasetTicks(rows, colours, true);
        }
        function test_dataset_ticks_survive_label_thinning_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_dataset_ticks_survive_label_thinning(data) {
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/scan_template/project"));
            const count = Input.dense(SettingsProof, root, false);
            verify(Session.openProject(root), "Dense dataset ticks use independently generated measured files");
            Preferences.resetToDefaults();
            Preferences.scanStackedPalette = "earth";
            Style.Colors.theme = Style.Colors.LightTheme;
            chart = factory.createObject(surface, {
                project: Session.project,
                mode: data.mode,
                // There must be room for all 48 curves under the one-curve-per-12-pixel rule,
                // while the taller text still needs thinning.
                height: data.mode === "stacked" ? 760 : 500
            });
            ready(Session.project.scanViews);
            const selector = axisControl("y");
            choose(selector, selector.count - 1);
            // Every row: the Stacked baselines stand between 0 and 1, the Map's rows at their numbers.
            const range = data.mode === "stacked" ? [-.05, 1.05] : [-.5, count - .5];
            chart.zoomY = range;
            // The axis glides there, and a picture taken on the way shows the ticks at other heights.
            const rowsAxis = named("axes").axisY;
            tryVerify(() => Math.abs(rowsAxis.min - range[0]) < 1e-9 && Math.abs(rowsAxis.max - range[1]) < 1e-9, 3000, "The axis arrives at the full row viewport");
            surface.Window.window.update();
            verify(waitForRendering(chart), "Dense tick rows have a completed frame in their full row viewport");
            verify(rowLabels().length < count, "The dense tick witness reaches actual label thinning");
            const endpoints = Approved.colours(SettingsProof, "earth", "measured", 2, false, {
                scan: true
            });
            checkDatasetTicks(Array.from({
                length: count
            }, (_, i) => i), Array.from({
                length: count
            }, (_, i) => Oklab.gradient(endpoints[0], endpoints[1], i / (count - 1))), true);
        }
        function spacingSelector() {
            const control = named("toolbar.spacing");
            verify(control.visible && typeof control.textAt === "function", "The Stacked spacing gate reaches the named actual spacing combobox");
            return control;
        }
        function test_stacked_height_default_and_memory() {
            const scan = open("stacked", "rows");
            ready(scan);
            let selector = spacingSelector();
            const titles = ["Overlay", "Close", "Medium", "Wide", "Separate"];
            compare(selector.currentText, "Wide", "An unsaved Stacked spacing defaults to Wide");
            compare(selector.count, titles.length, "The spacing selector offers the five approved steps");
            for (let i = 0; i < titles.length; ++i)
                compare(selector.textAt(i), titles[i], "Every spacing label equals the independently approved sequence");
            for (const choice of [4, 1, 0]) {
                selector = spacingSelector();
                choose(selector, choice);
                compare(Session.project.stackedSpacing, titles[choice].toLowerCase(), "Actual spacing input updates the project view setting");
                Ui.saveProject(this, Session, "The selected spacing is written through the actual project save");
                chart.destroy();
                chart = null;
                Session.closeProject();
                verify(Session.openProject(projectLocation), "The actual saved spacing project reopens");
                chart = factory.createObject(surface, {
                    project: Session.project,
                    mode: "stacked"
                });
                ready(Session.project.scanViews);
                compare(spacingSelector().currentText, titles[choice], "Each nondefault spacing choice survives a project reopen");
            }
            chart.mode = "map";
            verify(waitForRendering(chart), "The chart switches to Map after spacing selection");
            verify(!Ui.rendered(findChild(chart, "scanView.stacked.toolbar.spacing")), "The spacing selector is exposed only for Stacked");
        }

        function test_stacked_height_changes_rise_not_rows_data() {
            return [
                {
                    tag: "value",
                    byIndex: false
                },
                {
                    tag: "file",
                    byIndex: true
                }
            ];
        }
        function test_stacked_height_changes_rise_not_rows(data) {
            const scan = open("stacked", "height");
            ready(scan);
            choose(axisControl("y"), data.byIndex ? 1 : 0);
            const rows = data.byIndex ? [0, 1, 2] : [100, 250, 400], selector = spacingSelector();
            const colours = Approved.patternColours(SettingsProof, "main", rows.length, false);
            for (const choice of [0, 1, 2, 3, 4]) {
                choose(selector, choice);
                const layer = named("layer");
                compare(rows.map((_, i) => scan.rowOf(i)), rows, "Height changes preserve the actual scientific dataset coordinates");
                for (let i = 0; i < rows.length; ++i)
                    fuzzyCompare(layer.rowOf(i), stackedAt(i, rows.length, 0), 1e-9, "A changed height places each Stacked baseline at the closed-form spacing rule");
                const height = stackedAt(0, rows.length, 1) - stackedAt(0, rows.length, 0);
                fuzzyCompare(layer.patternHeight, height, 1e-9, "The actual height equals the closed-form spacing height inside both half-em margins");
                checkDatasetTicks(rows, colours);
            }
        }

        function test_reverse_colour_group_and_memory_data() {
            return test_joint_labels_outside_axis_data();
        }
        function test_reverse_colour_group_and_memory(data) {
            const scan = open(data.mode, "rows");
            Style.Colors.theme = data.dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
            ready(scan);
            const colours = Approved.patternColours(SettingsProof, "main", 3, data.dark);
            if (data.mode === "map")
                verify(named("toolbar.direction").enabled, "The Map exposes its usable Normal and Inverted direction selector");

            for (const reversed of data.mode === "map" ? [true, false, true] : [false]) {
                if (data.mode === "map") {
                    choose(named("toolbar.direction"), reversed ? 2 : 1);
                    compare(Session.project.mapDirection, reversed ? "inverted" : "normal", "The Map selector updates the named project direction");
                    Ui.saveProject(this, Session, "The named Map direction saves in the actual project");
                    compare(Session.project.stackedSpacing, "wide", "Map direction changes preserve the independent Stacked spacing");
                    chart.destroy();
                    chart = null;
                    Session.closeProject();
                    verify(Session.openProject(projectLocation), "The actual saved Map direction project reopens");
                    chart = factory.createObject(surface, {project: Session.project, mode: "map", shown: true});
                    tryCompare(Session.project.scanViews, "loaded", Session.project.scanViews.count, 8000, "The reopened Map loads every independently written row");
                    compare(Session.project.mapDirection, reversed ? "inverted" : "normal", "Normal and Inverted survive the actual project persistence boundary");
                }
                settledFrame(chart, "The current palette and direction reach the actual pattern and tick pixels");
                checkDatasetTicks([100, 250, 700], colours);
                const layer = named("layer"), axes = named("axes"), frame = logicalImage(chart);
                const y = data.mode === "stacked" ? stackedAt(2, 3, 1) : 700;
                const at = layer.mapToItem(chart, layer.width * .4, (axes.axisY.max - y) / (axes.axisY.max - axes.axisY.min) * layer.height);
                const colour = data.mode === "stacked" ? colours[2] : reversed ? "#440154" : "#fde725";
                let drawn = false;
                for (let dy = -2; dy <= 2; ++dy)
                    drawn = drawn || ink(frame.pixel(Math.round(at.x), Math.round(at.y) + dy), rgb(colour), chart.colors.chartBackground);
                verify(drawn, "Stacked draws the approved dataset colour and Map draws the independently pinned viridis endpoint for its direction");
            }
        }
        // Capture just the production layer against the white test canvas.
        Component {
            id: reductionLayerFactory
            ScanLayer {
                width: 400
                height: 240
                scale: "linear"
                colourMap: "viridis"
                background: "white"
                smoothRows: false
                highlight: false
                gpu: false
                active: true
                spacing: 0
            }
        }

        function reductionProject(banks, regions, series = true, settings = null) {
            const root = SettingsProof.copyProject(Probe.repoUrl(
                ExampleRoots.fixed("pd-neut-tof_ferrite-austenite-beer_joint/project")));
            Input.reductionSeries(SettingsProof, root, banks, regions, series, settings);
            verify(Session.openProject(root), "The analytic TOF project opens in the production session");
            return Session.project;
        }

        function reductionPlot(scan, mode, x, included = true) {
            if (reductionLayer)
                reductionLayer.destroy();
            scan.rowsByIndex = true;
            scan.includedOnly = included;
            reductionLayer = reductionLayerFactory.createObject(surface, {
                model: scan, mode, includedOnly: included, xMin: x[0], xMax: x[1],
                yMin: mode === "map" ? scan.rowOf(0) - 0.4 : -0.05,
                yMax: mode === "map" ? scan.rowOf(0) + 0.4 : 1.05
            });
            verify(reductionLayer !== null, "The fixture uses the real production scan layer");
            scan.wanted = true;
            tryVerify(() => scan.loaded > 0 && scan.failed === 0, 8000,
                "The production plot reads an authored row before sampling the reduction");
            return reductionLayer;
        }

        function sampleReduction(layer, x, y = null, radius = 0) {
            surface.Window.window.update();
            tryVerify(() => layer.redrawCount > 0, 5000,
                "A frame of the production reduction is drawn before observing pixels");
            const frame = logicalImage(layer);
            const px = Math.floor(layer.width * (x - layer.xMin) / (layer.xMax - layer.xMin));
            if (y === null && layer.mode === "map")
                return frame.pixel(px, Math.floor(layer.height / 2));
            const py = y === null ? 0 : Math.round(layer.height * (layer.yMax - y) / (layer.yMax - layer.yMin));
            const top = y === null ? 0 : Math.max(0, py - radius);
            const bottom = y === null ? layer.height - 1 : Math.min(layer.height - 1, py + radius);
            let coverage = 0;
            const halfWidth = y === null ? 0 : 1;
            for (let row = top; row <= bottom; ++row)
                for (let column = Math.max(0, px - halfWidth); column <= Math.min(layer.width - 1, px + halfWidth); ++column)
                    coverage = Math.max(coverage, reductionInk(frame.pixel(column, row)));
            return coverage;
        }

        function reductionInk(pixel) {
            return 1 - Math.min(pixel.r, pixel.g, pixel.b);
        }

        function mapCount(layer, x, value, low, high, requirement) {
            const pixel = sampleReduction(layer, x);
            const colour = layer.mapColour((value - low) / (high - low));
            verify(pixel.a > 0.95 && ["r", "g", "b"].every(c => Math.abs(pixel[c] - colour[c]) <= 0.015),
                requirement + "; actual " + pixel + ", expected " + colour);
        }

        function test_sparse_map_break_pixel_keeps_the_highest_fitted_sample() {
            const bank = [[0.8, 1], ...[1.04, 1.05, 1.06, 1.07].map(d => [d, 0, 0]),
                          [1.1, 1], [1.5, 100], [1.9, 1], [2.8, 1]];
            const project = reductionProject([bank, bank], []);
            const scan = project.scanViews;
            scan.rowsExperiment = 0;
            scan.xAxis = "d_spacing";
            const layer = reductionPlot(scan, "map", [0.75, 2.85]);
            mapCount(layer, 1.5, 100, 1, 100,
                "The resolved fitted peak reaches the high end of the actual Map palette");
            compare(reductionInk(sampleReduction(layer, 1.05)), 0,
                "Four neighbouring dead channels leave a blank Map column");

            const frame = layer.redrawCount;
            layer.xMin = 0;
            layer.xMax = layer.width;
            tryVerify(() => layer.redrawCount > frame, 5000,
                "The sparse Map paints with each unit of d occupying one plot column");
            verify(bank.length < layer.width && [1.1, 1.5, 1.9].every(d => Math.floor(d) === 1),
                "Three fitted samples occupy the same authored sparse column after zooming out");
            mapCount(layer, 1.5, 100, 1, 100,
                "The shared Map column still paints the 100-count sample beside the break and the two 1-count samples");
            compare(layer.valueAt(0, 1.15), 100,
                "The Map reports the painted maximum even when the pointer is closer to the 1-count sample");
        }

        function test_scan_readout_stops_at_the_painted_endpoint_data() {
            return [
                {tag: "map", mode: "map"},
                {tag: "stacked", mode: "stacked"},
                {tag: "stacked-flat-cap-within-half-pixel", mode: "stacked", kind: "flat"},
                {tag: "stacked-isolated-stroke", mode: "stacked", kind: "isolated"}
            ];
        }

        function test_scan_readout_stops_at_the_painted_endpoint(data) {
            const isolated = data.kind === "isolated";
            const pixel = 4 / (400 * surface.Screen.devicePixelRatio);
            const endpoint = isolated ? 1 + 100.1 * pixel : data.kind ? 1 + 100.9 * pixel : 2.0015;
            const probe = data.kind ? endpoint + 0.3 * pixel : 2.0105;
            // Four neighbouring dead channels end the drawn line; it runs on past three.
            const dead = (from, to) => [0, 1, 2, 3].map(i => [from + i * (to - from) / 3, 0, 0]);
            const bank = isolated
                ? [[1, 20], ...dead(endpoint - 8 * pixel, endpoint - 5 * pixel), [endpoint, 60],
                   ...dead(endpoint + 5 * pixel, endpoint + 8 * pixel), [5, 80]]
                : [[1, 20], [endpoint, 20],
                   ...(data.kind ? dead(endpoint + 2 * pixel, endpoint + 4 * pixel) : dead(2.02, 2.035)),
                   [data.kind ? endpoint + 5 * pixel : 2.045, 80], [5, 80]];
            const scan = reductionProject([bank, bank], []).scanViews;
            scan.rowsExperiment = 0;
            scan.xAxis = "d_spacing";
            const layer = reductionPlot(scan, data.mode, [1, 5]);
            surface.Window.window.update();
            tryVerify(() => layer.redrawCount > 0, 5000, "The endpoint witness observes an actual completed reduction");
            const frame = data.kind ? grabImage(layer) : logicalImage(layer);
            const column = x => Math.floor((x - 1) * frame.width / 4);
            function painted(x) {
                if (data.mode === "map")
                    return reductionInk(frame.pixel(column(x), Math.floor(frame.height / 2))) > 0.05;
                for (let y = 0; y < frame.height; ++y)
                    if (reductionInk(frame.pixel(column(x), y)) > 0.05)
                        return true;
                return false;
            }
            verify(painted(endpoint), "The fitted endpoint supplies a Map pixel or Stacked stroke");
            if (data.kind) {
                verify((probe - endpoint) * frame.width / 4 < 0.5,
                    "The read-out probe is less than half a rendered pixel from the authored observation");
            }
            if (isolated) {
                verify(painted(probe), "The short stroke for the isolated sample paints under the off-centre probe");
                compare(layer.valueAt(0, probe), 60,
                    "The isolated sample remains readable along its actual painted stroke");
                return;
            }
            compare(column(probe), column(endpoint) + 1,
                "The pointer is in the pixel immediately after the fitted endpoint's pixel");
            verify(probe - endpoint < 4 / frame.width,
                "The adjacent pixel probes within one pixel width of the same endpoint");
            verify(!painted(probe), "The adjacent column is empty in the actual chart image");
            compare(layer.valueAt(0, endpoint), 20, "The drawn endpoint keeps its authored count");
            verify(Number.isNaN(layer.valueAt(0, probe)),
                "The read-out has no value where the next Map column or Stacked stroke is empty");
        }

        function test_included_line_runs_on_past_three_unmeasured_points_data() {
            const rows = [];
            for (const mode of ["map", "stacked"])
                for (const [kind, dead, region, joined] of [
                    ["three-unmeasured", [2.4, 2.75, 3.1], [], true],
                    ["four-unmeasured", [2.3, 2.6, 2.9, 3.2], [], false],
                    ["one-point-region", [], [[2.75, 2.75]], false],
                    ["region-on-one-unmeasured", [2.75], [[2.75, 2.75]], false]
                ])
                    rows.push({tag: mode + "-" + kind, mode, dead, region, joined});
            return rows;
        }

        function test_included_line_runs_on_past_three_unmeasured_points(data) {
            const gap = data.dead.length ? data.dead.map(d => [d, 0, 0]) : [[2.75, 900]];
            const bank = [[1, 20], [2, 20], ...gap, [3.5, 80], [5, 80]];
            const scan = reductionProject([bank, bank], [data.region, data.region]).scanViews;
            scan.rowsExperiment = 0;
            scan.xAxis = "d_spacing";
            const layer = reductionPlot(scan, data.mode, [1, 5]);
            const at = d => {
                const sample = sampleReduction(layer, d);
                return data.mode === "map" ? reductionInk(sample) : sample;
            };
            verify(at(1.5) > 0.2 && at(4.5) > 0.2, "The measured stretches on both sides are drawn");
            for (const d of [2.2, 2.5, 3, 3.3])
                verify(data.joined ? at(d) > 0.2 : at(d) === 0,
                    (data.joined ? "The line runs on past three unmeasured points at d " : "The line is broken at d ") + d);
            // Halfway from 20 counts at 2 to 80 counts at 3.5.
            if (data.joined && data.mode === "map")
                mapCount(layer, 2.75, 50, 20, 80, "The Map joins the two measured neighbours by a straight line");
            compare(layer.valueAt(0, 2), 20, "The measured point before the gap keeps its count");
            compare(layer.valueAt(0, 3.5), 80, "The measured point after the gap keeps its count");
            for (const d of [2.5, 2.75, 3])
                verify(Number.isNaN(layer.valueAt(0, d)), "No intensity is read where nothing was measured, at d " + d);
        }

        // The offscreen platform draws in software alone. tests/integration/app/test_scan_view_content.py runs the
        // GPU rows by name, on a display.
        readonly property var renderers: Qt.platform.pluginName === "offscreen" ? ["software"] : ["gpu", "software"]

        function test_scan_box_zoom_keeps_the_hover_dataset_data() {
            const cases = [];
            for (const mode of ["map", "stacked"])
                for (const renderer of renderers)
                    for (const hover of ["cold", "named"])
                        cases.push({tag: [mode, renderer, hover].join("-"), mode, renderer, hover});
            return cases;
        }

        function test_scan_box_zoom_keeps_the_hover_dataset(data) {
            const scan = open(data.mode, "rows");
            const project = Session.project;
            Preferences.patternHoverShown = true;
            Preferences.chartSubtractBackground = false;
            Preferences.scanRenderer = data.renderer;
            project.stackedSpacing = "separate";
            scan.rowsByIndex = true;
            ready(scan);
            const axes = named("axes"), layer = named("layer"), pointer = named("pointer");
            const box = named("zoomBox"), tip = named("hover");
            const files = ["all594687.dat", "all594791.dat", "all594842.dat"];
            if (data.renderer === "gpu") {
                tryCompare(RenderingInfo, "detected", true, 3000, "The scene graph identifies its real renderer");
                verify(RenderingInfo.api !== "Software", "A row that draws on the GPU needs a display that has one");
            }
            tryCompare(layer, "gpu", data.renderer === "gpu", 3000,
                "The production plot uses the requested rendering path");
            compare([0, 1, 2].map(row => scan.rowText(row)), files,
                "The fixture publishes the three independently named files in file order");
            project.currentExperimentIndex = 2;
            tryCompare(chart, "currentRow", 2, 3000, "A third row is selected before the gesture");
            const defaultX = axes.axisX.max - axes.axisX.min, defaultY = axes.axisY.max - axes.axisY.min;
            if (data.mode === "stacked") {
                chart.setZoom([axes.axisX.min, axes.axisX.max], [-0.1, 1.1]);
                tryVerify(() => Math.abs(axes.axisY.min + 0.1) < 1e-8 &&
                    Math.abs(axes.axisY.max - 1.1) < 1e-8, 3000,
                    "The Stacked zoom settles with room around both authored strokes");
            }

            function at(row, x) {
                const y = data.mode === "map" ? scan.rowOf(row) : layer.curveAt(row, x);
                verify(Number.isFinite(y),
                    "The authored dataset " + files[row] + " is drawn at x = " + x);
                const point = [pointer.width * (x - axes.axisX.min) / (axes.axisX.max - axes.axisX.min),
                    pointer.height * (axes.axisY.max - y) / (axes.axisY.max - axes.axisY.min)];
                verify(point[0] > 0 && point[0] < pointer.width &&
                    point[1] > 0 && point[1] < pointer.height,
                    "Each authored endpoint addresses the interior of the actual mouse area: " + point);
                return point;
            }
            function names(row) {
                return tip.visible && tip.dataset === row &&
                    Render.texts(tip).some(item => item.visible && item.text === files[row]);
            }

            mouseMove(surface, 2, 2);
            tryCompare(pointer, "containsMouse", false, 3000, "The pointer starts outside the plot");
            verify(!tip.visible, "Before any hover the plot has no dataset read-out");
            const start = at(0, 42), alongFirst = at(0, 55), end = at(1, 82);
            if (data.hover === "named") {
                mouseMove(pointer, start[0], start[1]);
                tryVerify(() => names(0), 3000, "Ordinary hover names the first authored file");
                const revision = layer.drawnRevision;
                verify(Number.isFinite(revision), "The resting pointer has a completed drawing to compare");
                Preferences.chartIncludedOnly = !Preferences.chartIncludedOnly;
                surface.Window.window.update();
                tryVerify(() => layer.drawnRevision !== revision, 3000,
                    "A real redraw completes while the pointer rests on the first file");
                verify(names(0), "The resting pointer still names the first file after the redraw");
            }

            const fullX = axes.axisX.max - axes.axisX.min, fullY = axes.axisY.max - axes.axisY.min;
            const permitted = () => data.hover === "named" ? names(0) : !tip.visible;
            let hoverStayed = true;
            function observeHeldHover() {
                if (pointer.pressed && pointer.containsMouse)
                    hoverStayed = permitted() && hoverStayed;
            }
            tip.visibleChanged.connect(observeHeldHover);
            tip.datasetChanged.connect(observeHeldHover);
            const tipName = named("hover.name");
            tipName.segmentsChanged.connect(observeHeldHover);
            mousePress(pointer, start[0], start[1], Qt.LeftButton);
            tryCompare(pointer, "pressed", true, 3000, "The real left button remains held on the plot");
            verify(pointer.containsMouse, "Pressing starts inside the actual plot");
            observeHeldHover();
            mouseMove(pointer, alongFirst[0], alongFirst[1], -1, Qt.LeftButton);
            tryCompare(box, "visible", true, 3000, "Held movement first draws along the starting dataset");
            verify(pointer.containsMouse, "The first held move stays inside the actual plot");
            observeHeldHover();
            mouseMove(pointer, end[0], end[1], -1, Qt.LeftButton);
            tryVerify(() => box.visible && box.width > 4 && box.height > 4, 3000,
                "The held gesture now draws a real zoom box across both authored coordinates");
            verify(pointer.containsMouse, "The held move across both files stays inside the plot");
            observeHeldHover();
            mouseRelease(pointer, end[0], end[1], Qt.LeftButton);
            tip.visibleChanged.disconnect(observeHeldHover);
            tip.datasetChanged.disconnect(observeHeldHover);
            tipName.segmentsChanged.disconnect(observeHeldHover);
            tryVerify(() => !box.visible && axes.axisX.max - axes.axisX.min < fullX &&
                axes.axisY.max - axes.axisY.min < fullY, 3000,
                "Release completes the existing box zoom on both axes");
            compare(project.currentExperimentIndex, 2, "Box zoom does not select another dataset");
            mouseClick(pointer, pointer.width / 2, pointer.height / 2, Qt.RightButton);
            tryVerify(() => Math.abs(axes.axisX.max - axes.axisX.min - defaultX) < 1e-8 &&
                Math.abs(axes.axisY.max - axes.axisY.min - defaultY) < 1e-8, 3000,
                "The existing secondary click restores both full ranges");
            surface.Window.window.update();
            verify(waitForRendering(chart), "The restored ranges reach a completed chart frame");
            if (data.mode === "stacked")
                tryVerify(() => Number.isFinite(layer.curveAt(1, 72)), 3000,
                    "The restored Stacked drawing has the second file's click target");
            const click = at(1, 72);
            mouseMove(pointer, click[0], click[1]);
            tryVerify(() => names(1), 3000, "A later ordinary hover names the second authored file");
            mouseClick(pointer, click[0], click[1], Qt.LeftButton);
            tryCompare(project, "currentExperimentIndex", 1, 3000,
                "An ordinary left click still selects the file under the pointer");
            verify(hoverStayed, data.hover === "named" ?
                "The named tooltip stays visible with its authored filename throughout the drag" :
                "Dragging across drawn data cannot start a dataset read-out");
        }

        function test_stacked_spacing_keeps_the_named_hover_data() {
            return renderers.map(renderer => ({tag: renderer, renderer}));
        }

        function test_stacked_spacing_keeps_the_named_hover(data) {
            const scan = open("stacked", "hover-placement"), project = Session.project;
            Preferences.patternHoverShown = true;
            Preferences.chartSubtractBackground = false;
            Preferences.scanRenderer = data.renderer;
            project.stackedSpacing = "separate";
            scan.rowsByIndex = true;
            ready(scan);
            const layer = named("layer"), axes = named("axes"), pointer = named("pointer");
            const tip = named("hover"), intensity = named("hover.intensity");
            const files = ["all594687.dat", "all594791.dat", "all594842.dat"];
            compare([0, 1, 2].map(row => scan.rowText(row)), files,
                "The spacing witness publishes its three authored filenames");
            if (data.renderer === "gpu") {
                tryCompare(RenderingInfo, "detected", true, 3000, "The scene graph identifies its real renderer");
                verify(RenderingInfo.api !== "Software", "A row that draws on the GPU needs a display that has one");
            }
            tryCompare(layer, "gpu", data.renderer === "gpu", 3000,
                "The placement witness draws through the requested renderer");
            chart.setZoom([10, 112.4], [-0.1, 1.1]);
            // The three traces share the plot's height but for the margin kept clear at its bottom and top.
            const margin = layer.edgeMargin / layer.height;
            verify(margin > 0 && margin < 0.1, "The plot keeps its few pixels clear above and below the stack");
            tryVerify(() => Math.abs(layer.yMin + 0.1) < 1e-8 && Math.abs(layer.yMax - 1.1) < 1e-8 &&
                Math.abs(layer.displayMin) < 1e-8 && Math.abs(layer.displayMax - 255) < 1e-8 &&
                Math.abs(layer.patternHeight - (1 - 2 * margin) / 3) < 1e-8, 3000,
                "The separated traces have the authored zero-to-255 count scale and fixed viewport");
            const bounds = () => [axes.axisX.min, axes.axisX.max, axes.axisY.min, axes.axisY.max];
            const viewport = bounds();
            const yPixel = y => pointer.height * (1.1 - y) / 1.2;
            const namedFile = row => tip.visible && tip.dataset === row &&
                Render.texts(tip).some(item => item.visible && item.text === files[row]);
            const namedCount = (row, count) => namedFile(row) && intensity.visible &&
                tip.value === count && Number(intensity.text.split(":").pop().trim()) === count;
            const originalY = yPixel(margin + (1 + 192 / 255) * (1 - 2 * margin) / 3);
            const anchorAfter = yPixel(margin + 192 / 255 * (1 - 2 * margin));
            verify(Math.abs(originalY - anchorAfter) > 10,
                "The authored second file moves far enough to distinguish the two tooltip positions");
            mouseMove(pointer, pointer.width / 2, originalY);
            tryVerify(() => namedCount(1, 192), 3000,
                "Ordinary hover names the second file and shows its authored 192-count plateau");
            const fixed = [pointer.mouseX, pointer.mouseY, pointer.atX];
            const revision = layer.drawnRevision;
            verify(fixed.every(Number.isFinite) && Number.isFinite(revision),
                "The witness records the real stationary pointer and horizontal reduction");
            project.stackedSpacing = "overlay";
            tryVerify(() => Math.abs(layer.patternHeight - (1 - 2 * margin)) < 1e-8, 3000,
                "The new spacing overlays the traces using the full placement height");
            chart.Window.window.update();
            verify(waitForRendering(chart), "The placement change paints a completed chart frame");
            compare(bounds(), viewport, "Changing spacing leaves both viewport axes fixed");
            compare(layer.drawnRevision, revision, "Changing spacing reuses the horizontal reduction");
            compare([pointer.mouseX, pointer.mouseY, pointer.atX], fixed,
                "The pointer has not moved during the placement change");
            verify(namedCount(1, 192),
                "The resting tooltip still names the second file and shows its authored count");
            verify(Math.abs(tip.anchorY - anchorAfter) < 1,
                "The tooltip anchors to the named second file's new curve height");
            const above = anchorAfter - tip.height - chart.em * 0.5;
            const expectedTop = above >= 0 ? above : anchorAfter + chart.em;
            verify(Math.abs(tip.y - expectedTop) < 1,
                "The visible tooltip moves with the named curve's anchor");
            mouseMove(pointer, fixed[0] + 4, fixed[1]);
            tryVerify(() => namedCount(2, 149), 3000,
                "An ordinary move can now name the third file drawn under the old pointer");
        }

        function test_stationary_scan_hover_follows_the_drawn_row_data() {
            return [{tag: "map", mode: "map"}, {tag: "stacked", mode: "stacked"}];
        }

        function test_stationary_scan_hover_follows_the_drawn_row(data) {
            Preferences.resetToDefaults();
            Preferences.patternYScale = "linear";
            Preferences.patternHoverShown = true;
            Preferences.chartSubtractBackground = false;
            Preferences.chartIncludedOnly = true;
            const bank = [[1, 20], [2, 20], [2.8, 100], [3, 100], [3.2, 100], [4, 80], [5, 80]];
            const project = reductionProject([bank, bank], [[[3.25, 3.3]], []]);
            const scan = project.scanViews;
            scan.rowsExperiment = 0;
            project.stackedSpacing = "separate";
            project.patternXAxis = "d_spacing";
            chart = factory.createObject(surface, {project, mode: data.mode});
            ready(scan);
            tryCompare(scan, "dShown", true, 8000, "The stationary hover displays the authored physical axis");
            const layer = named("layer"), pointer = named("pointer");
            const tip = named("hover"), intensity = named("hover.intensity");
            tryVerify(() => Math.abs(layer.xMin - 1) < 1e-8 && Math.abs(layer.xMax - 5) < 1e-8,
                3000, "The stationary pointer starts over the midpoint of the full physical range");
            const ordinate = data.mode === "map" ? scan.rowOf(0) : layer.curveAt(0, 3);
            mouseMove(pointer, pointer.width / 2, (layer.yMax - ordinate) / (layer.yMax - layer.yMin) * pointer.height);
            const namedFirst = () => tip.visible && tip.dataset === 0;
            const readsPeak = () => namedFirst() && intensity.visible && intensity.text !== "" &&
                Math.abs(tip.value - 100) < 1e-8;
            tryVerify(readsPeak, 3000, "The initial visible hover reports the authored 100-count plateau");
            function position() {
                const coordinates = [pointer.mouseX, pointer.mouseY, pointer.atX];
                verify(coordinates.every(value => Number.isFinite(value)),
                    "The chart supplies both pointer pixels and a finite physical x coordinate");
                verify(Math.abs(pointer.atX - 3) <= 2 / pointer.width + 1e-8,
                    "The pointer is over the authored plateau at d = 3 within half a mouse pixel");
                return coordinates;
            }
            const fixed = position();

            function afterDrawing(action, included, expected, description) {
                const builds = layer.traceBuildCount;
                action();
                tryVerify(() => scan.includedOnly === included && scan.pending === 0 &&
                    !project.calculating && layer.traceBuildCount > builds, 8000,
                    description + " settles and repaints the measured row");
                tryVerify(() => expected ? readsPeak() : namedFirst() && !intensity.visible &&
                    Number.isNaN(tip.value), 3000,
                    description + " keeps the first file named and refreshes its visible intensity");
                compare(position(), fixed,
                    description + " leaves the pointer and the addressed physical coordinate in place");
            }
            tryVerify(() => project.readyForEdit(), 8000, "The template is ready before its ordinary region edit");
            afterDrawing(() => {
                verify(project.currentExperiment.excludedRegions.setStart(0, 2713),
                    "The authored region moves to cover the plateau while the pointer stays in the chart");
            }, true, false, "Editing the exclusion");
            afterDrawing(() => { Preferences.chartIncludedOnly = false; }, false, true, "Showing the full range");
            afterDrawing(() => { Preferences.chartIncludedOnly = true; }, true, false, "Returning to Included only");
            afterDrawing(() => project.undo(), true, true, "Undoing the region edit");
        }

        function test_stationary_stacked_hover_survives_project_and_row_switch() {
            Preferences.resetToDefaults();
            Preferences.patternYScale = "linear";
            Preferences.patternHoverShown = true;
            Preferences.chartSubtractBackground = false;
            const first = [[1, 5], [2, 17], [3, 17], [4, 5]];
            const second = [[1, 9], [1.8, 63], [3.6, 63], [5, 9]];
            const example = ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project");
            const oldLocation = SettingsProof.copyProject(example), newLocation = SettingsProof.copyProject(example);
            Input.reductionSeries(SettingsProof, oldLocation, [first, first], []);
            Input.reductionSeries(SettingsProof, newLocation, [second, second], []);
            verify(Session.openProject(oldLocation), "The first authored series opens before the chart gains a pointer");
            const oldProject = Session.project;
            oldProject.scanViews.rowsExperiment = 0;
            oldProject.stackedSpacing = "separate";
            oldProject.patternXAxis = "d_spacing";
            chart = factory.createObject(surface, {project: Qt.binding(() => Session.project), mode: "stacked"});
            ready(oldProject.scanViews);
            const layer = named("layer"), pointer = named("pointer");
            const tip = named("hover"), intensity = named("hover.intensity");
            tryVerify(() => Math.abs(layer.xMin - 1) < 1e-8 && Math.abs(layer.xMax - 4) < 1e-8,
                3000, "The first project has its authored plotted domain in d");
            const ordinate = layer.curveAt(0, 2.5);
            verify(Number.isFinite(ordinate), "The first project's plateau supplies a drawn Stacked stroke");
            mouseMove(surface, 2, 2);
            tryCompare(pointer, "containsMouse", false, 3000,
                "The pointer starts outside before moving over the first project");
            mouseMove(pointer, pointer.width / 2, (layer.yMax - ordinate) / (layer.yMax - layer.yMin) * pointer.height);
            tryVerify(() => tip.visible && intensity.visible && tip.value === 17, 3000,
                "The pointer begins on the first project's authored 17-count plateau");

            const readNew = () => !pointer.containsMouse || !tip.visible || !intensity.visible || tip.value === 63;
            const oldBuilds = layer.traceBuildCount;
            verify(Session.openProject(newLocation), "Opening the second series replaces the chart model under the still pointer");
            const project = Session.project, scan = project.scanViews;
            verify(chart.project === project && project !== oldProject,
                "The existing chart follows the replacement session project");
            verify(readNew(), "Replacing the series makes any previously selected intensity unavailable immediately");
            scan.rowsExperiment = 0;
            project.stackedSpacing = "separate";
            project.patternXAxis = "d_spacing";
            tryVerify(() => {
                verify(readNew(), "The waiting replacement chart exposes no intensity from the retired drawing");
                return scan.pending === 0 && scan.loaded > 0 && Math.abs(layer.xMax - 5) < 1e-8 &&
                    layer.traceBuildCount > oldBuilds && layer.valueAt(0, 3) === 63;
            }, 8000, "The replacement trace reaches the chart with its authored range and 63-count plateau");
            tryCompare(scan, "rowsByBank", false, 3000, "The replacement chart initially shows series points");
            const pointBuilds = layer.traceBuildCount;
            scan.rowsByBank = true;
            verify(readNew(), "Switching to bank rows exposes no intensity from the retired drawing");
            tryVerify(() => {
                verify(readNew(), "The waiting bank-row chart exposes no intensity from the retired drawing");
                return scan.rowsByBank && scan.pending === 0 && scan.loaded > 0 &&
                    layer.traceBuildCount > pointBuilds && layer.valueAt(0, 3) === 63;
            }, 8000, "The bank-row reduction rebuilds from the replacement series");
            verify(readNew(), "The settled chart can report only the replacement bank's authored intensity");
        }

        function test_included_scan_hover_respects_a_dead_channel_data() {
            const rows = [];
            for (const mode of ["map", "stacked"])
                for (const source of ["series", "plain-scan", "joint"])
                    rows.push({tag: mode + "-" + source, mode, source});
            return rows;
        }

        function test_included_scan_hover_respects_a_dead_channel(data) {
            Preferences.resetToDefaults();
            Preferences.patternYScale = "linear";
            Preferences.patternHoverShown = true;
            Preferences.chartSubtractBackground = false;
            Preferences.chartIncludedOnly = true;
            const bank = [[1, 20], [1.5, 20], [2, 20], [3, 0, 0], [4, 80], [4.5, 80], [5, 80]];
            const other = bank.map(([d, count, sigma = 1]) => [d, sigma ? count + 5 : count, sigma]);
            const joint = data.source === "joint";
            const project = reductionProject([bank, data.source === "plain-scan" ? null : other], [],
                data.source === "series", joint ? {ferrite: 1, austenite: 1} : null);
            const scan = project.scanViews;
            if (data.source === "series")
                scan.rowsExperiment = 0;
            project.stackedSpacing = "separate";
            project.patternXAxis = "d_spacing";
            chart = factory.createObject(surface, {project, mode: data.mode});
            ready(scan);
            compare(scan.series, data.source === "series", "The hover reads the intended kind of scan storage");
            compare(scan.joint, joint, "Only the joint witness reads held experiments directly");
            tryCompare(scan, "xAxis", "d_spacing", 8000, "The hover's axis has the independently authored d coordinates");
            tryCompare(scan, "dShown", true, 8000, "The chart has placed the measured samples in d");
            tryCompare(scan, "includedOnly", true, 2000, "The visible chart is in Included only");
            const layer = named("layer"), pointer = named("pointer");
            const tip = named("hover"), intensity = named("hover.intensity");
            const row = scan.rowOf(0);
            const vertical = data.mode === "map" ? [row - 0.4, row + 0.4] : [-0.05, 1.05];
            chart.setZoom([1, 5], vertical);
            tryVerify(() => Math.abs(layer.xMin - 1) < 1e-8 && Math.abs(layer.xMax - 5) < 1e-8 &&
                Math.abs(layer.yMin - vertical[0]) < 1e-8 && Math.abs(layer.yMax - vertical[1]) < 1e-8,
                3000, "The pointer uses the settled pixel geometry for both measured stretches");
            chart.Window.window.update();
            verify(waitForPolish(chart) && waitForRendering(chart),
                "The production plot is drawn before moving the real pointer");

            function move(d, ordinate) {
                mouseMove(pointer, (d - layer.xMin) / (layer.xMax - layer.xMin) * pointer.width,
                    (layer.yMax - ordinate) / (layer.yMax - layer.yMin) * pointer.height);
            }
            function ordinate(d) {
                return data.mode === "map" ? row : layer.curveAt(0, d);
            }
            for (const [d, expected] of [[1.5, 20], [4.5, 80]]) {
                move(d, ordinate(d));
                tryVerify(() => pointer.hovered === 0 && tip.visible && intensity.visible &&
                    Math.abs(tip.value - expected) < 1e-8, 2000,
                    "The visible hover label reports the authored " + expected + " counts on the measured stretch");
            }
            compare(layer.valueAt(0, 2), 20, "The fitted observation at the left endpoint remains readable");
            compare(layer.valueAt(0, 4), 80, "The fitted observation at the right endpoint remains readable");
            move(3, ordinate(1.5));
            verify(!tip.visible || !intensity.visible || intensity.text === "",
                "The actual hover prints no intensity over the unmeasured gap");
            verify(Number.isNaN(layer.valueAt(0, 3)),
                "The plot supplies no read-out between fitted stretches even if the dataset is selected");
        }

        function test_series_mask_edit_recovers_thinned_sample_data() {
            return [{tag: "single-bank", merged: false}, {tag: "merged-banks", merged: true}];
        }

        function test_series_mask_edit_recovers_thinned_sample(data) {
            const filler = Array.from({length: 8200}, (_, i) =>
                [i < 4100 ? 1 + 0.8 * i / 4100 : 3 + 2 * (i - 4100) / 4099,
                 i === 8199 ? 250 : 1]);
            const left = 2, middle = 2.00001, right = 2.00002;
            const insertion = data.merged ? [[left, 10], [middle, 190]]
                                          : [[left, 10], [middle, 190], [right, 230]];
            const a = [...filler.slice(0, 4100), ...insertion, ...filler.slice(4100)];
            const b = data.merged ? [[1, 1], [right, 230], [5, 250]] : [[1, 1], [5, 250]];
            const narrow = d => [d + 0.000002, d + 0.000003];
            const project = reductionProject([a, b], data.merged
                ? [[narrow(left)], [narrow(right)]] : [[narrow(left), narrow(right)], []]);
            const scan = project.scanViews;
            project.currentBank = 0;
            const first = project.currentExperiment.excludedRegions;
            project.currentBank = 1;
            const second = project.currentExperiment.excludedRegions;
            scan.rowsExperiment = data.merged ? -1 : 0;
            const layer = reductionPlot(scan, "map", [1.9999599, 2.0000399]);
            mapCount(layer, left, 10, 1, 250, "The first of the three fitted observations supplies its Map column");
            mapCount(layer, right, 230, 1, 250, "The other fitted extremum supplies its Map column");

            function edit(regions, row, time) {
                tryVerify(() => project.readyForEdit(), 5000, "The preceding bank edit settles");
                const builds = layer.traceBuildCount;
                verify(regions.setStart(row, time - 0.00005), "The authored region moves onto its bank's extremum");
                tryVerify(() => layer.traceBuildCount > builds && !project.calculating && project.readyForEdit(), 5000,
                    "The edited bank mask settles and the chart rebuilds its rendered reduction");
            }

            edit(first, 0, 13 + 1000 * left);
            edit(data.merged ? second : first, data.merged ? 0 : 1,
                 data.merged ? -19 + 2500 * right : 13 + 1000 * right);
            mapCount(layer, middle, 190, 1, 250,
                "After excluding both extrema, the middle fitted observation still supplies its Map column");
            compare(reductionInk(sampleReduction(layer, left)), 0, "The newly excluded first extremum is absent from the Map");
            if (data.merged) {
                const interpolated = 190 + (1 - 190) * (right - middle) / (3 - middle);
                mapCount(layer, right, interpolated, 1, 250,
                    "At the excluded other-bank extremum, the fitted bank still supplies its own Map intensity");
            } else {
                compare(reductionInk(sampleReduction(layer, right)), 0, "The newly excluded other extremum is absent from the Map");
            }
            for (let i = 0; i < 2; ++i) {
                const builds = layer.traceBuildCount;
                project.undo();
                tryVerify(() => layer.traceBuildCount > builds && !project.calculating && project.readyForEdit(), 5000,
                    "Undo of each bank mask reaches the plot");
            }
            mapCount(layer, left, 10, 1, 250, "Undo restores the first extremum to the drawn reduction");
            mapCount(layer, right, 230, 1, 250, "Undo restores the other extremum to the drawn reduction");
        }

        function test_series_exclusion_breaks_the_drawn_gap_data() {
            const rows = [];
            for (const mode of ["map", "stacked"])
                for (const merged of [false, true])
                    rows.push({tag: mode + (merged ? "-merged" : "-between-channels"), mode, merged});
            return rows;
        }

        function test_series_mask_reread_refusal_clears_and_recovers_the_row() {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project"));
            const leftBank = [[1, 1], [2, 190], [3, 80], [5, 250]];
            Input.reductionSeries(SettingsProof, root, [leftBank, [[1, 1], [5, 250]]], [[[2.01, 2.02]], []]);
            verify(Session.openProject(root), "Both authored files open in the real series view");
            const project = Session.project;
            project.currentBank = 0;
            const scan = project.scanViews;
            scan.rowsExperiment = 0;
            const layer = reductionPlot(scan, "map", [1, 5]);
            function showRow(index) {
                const frame = layer.redrawCount;
                layer.yMin = scan.rowOf(index) - 0.4;
                layer.yMax = scan.rowOf(index) + 0.4;
                tryVerify(() => layer.redrawCount > frame, 5000,
                    "The Map requests and redraws the chosen file's band");
            }
            showRow(1);
            tryCompare(scan, "loaded", 2, 8000, "The later file is visible before the edit");
            mapCount(layer, 2, 190, 1, 250, "The later file initially supplies the fitted peak");

            const file = "scan/later_expt_n2.xye";
            verify(SettingsProof.remove(root, file), "The visible file becomes unavailable before the edit");
            tryVerify(() => project.readyForEdit(), 8000, "The template is ready for its region edit");
            const frame = layer.redrawCount;
            verify(project.currentExperiment.excludedRegions.setStart(0, 2012.95),
                "Moving the region onto the peak requests fresh membership for the visible row");
            tryVerify(() => scan.failed > 0 && scan.pending === 0 && layer.redrawCount > frame, 8000,
                "The failed replacement has settled and the chart has redrawn");
            verify(scan.error.indexOf("later") >= 0, "The failed replacement names its unavailable file");
            compare(reductionInk(sampleReduction(layer, 2)), 0, "The unavailable row no longer paints its stale fitted peak");
            compare(reductionInk(sampleReduction(layer, 3)), 0, "The unavailable row publishes none of its old points");

            const restored = "1013 1 1\n2013 190 1\n3013 220 1\n5013 250 1\n";
            verify(SettingsProof.write(root, file, restored), "The returned file has a distinguishable measured intensity");
            showRow(0);
            showRow(1);
            tryVerify(() => scan.failed === 0 && scan.pending === 0 &&
                reductionInk(sampleReduction(layer, 3)) > 0.1, 8000, "Returning to the file reads and paints it again");
            mapCount(layer, 3, 220, 1, 250, "Recovery reads the new measured intensity from disk");
            compare(reductionInk(sampleReduction(layer, 2)), 0, "The recovered file follows the edited exclusion");
            const builds = layer.traceBuildCount;
            project.undo();
            tryVerify(() => layer.traceBuildCount > builds && !project.calculating && project.readyForEdit(), 8000,
                "A successful Undo still refreshes the recovered row");
            mapCount(layer, 2, 190, 1, 250, "Undo restores the fitted peak from the recovered file");
            mapCount(layer, 3, 220, 1, 250, "Undo retains the recovered file's new measured intensity");
        }

        function test_fragmented_series_cache_keeps_breaks_within_its_budget() {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project"));
            const rowCount = 1100;
            const template = [[1, 10], [4, 90]];
            Input.reductionSeries(SettingsProof, root, [template, template], []);
            for (const bank of ["expt_n2", "expt_s2"]) {
                const path = "experiments/" + bank + ".edi";
                const text = SettingsProof.text(root, path);
                const bare = text.replace(/loop_\n_background.id[\s\S]*?\n\n/, "");
                verify(bare !== text && SettingsProof.write(root, path, bare),
                    "The authored series starts with an empty manual background");
                for (const frame of ["first", "later"])
                    verify(SettingsProof.remove(root, "scan/" + frame + "_" + bank + ".xye"),
                        "Only the large authored set of files supplies series rows");
            }

            const half = start => Array.from({length: 2000}, (_, i) => {
                const dead = i % 2 && Math.abs(i - 1000) > 20;
                return [start + i / 2000, dead ? 0 : 20 + i / 50, dead ? 0 : 1];
            });
            const grid = [...half(1), ...[2.3, 2.4, 2.5, 2.6].map(d => [d, 0, 0]), ...half(3), [4, 90, 1]];
            const north = grid.map(([d, y, su]) => [(13 + 1000 * d).toFixed(4), y, su].join(" ")).join("\n") + "\n";
            for (let i = 0; i < rowCount; ++i) {
                const frame = "scan/frame" + String(i).padStart(4, "0");
                verify(SettingsProof.write(root, frame + "_expt_n2.xye", north) &&
                       SettingsProof.write(root, frame + "_expt_s2.xye", "2481 10 1\n9981 90 1\n"),
                    "Each series point has its real bank files with the authored observations");
            }
            verify(Session.openProject(root), "The fragmented detector series opens from actual files");
            const project = Session.project, scan = project.scanViews;
            verify(scan.series, "The fragmented rows use the series cache governed by ADR-0089");
            compare(scan.count, rowCount, "The cache exercise visits the complete authored series");
            scan.rowsByIndex = true;
            scan.rowsExperiment = 0;
            scan.includedOnly = true;
            scan.wanted = true;
            let peakBytes = 0;
            for (let first = 0; first < rowCount; first += 100) {
                const count = Math.min(100, rowCount - first);
                Probe.requestSeriesRows(scan, first, count);
                tryVerify(() => scan.pending === 0 && Probe.seriesBreakAt(scan, first + count - 1, 2.5), 20000,
                    "Each requested batch settles with an actual break across its four central unmeasured channels");
                compare(scan.failed, 0, "The cache pressure comes from successfully read series rows");
                peakBytes = Math.max(peakBytes, Probe.heldSeriesBytes(scan));
            }
            verify(peakBytes > 0 && peakBytes <= 64 * 1024 * 1024,
                "The series cache including both copies of its gap lists stays within 64 MiB (ADR-0089): " + peakBytes);
            const overBudget = [];
            function checkBudget(transition) {
                const bytes = Probe.heldSeriesBytes(scan);
                if (bytes <= 0 || bytes > 64 * 1024 * 1024)
                    overBudget.push(transition + " retained " + bytes + " bytes");
                verify(Probe.seriesBreakAt(scan, rowCount - 1, 2.5),
                    transition + " keeps the break across the last visited row's four central dead channels");
            }
            scan.xAxis = "d_spacing";
            for (const axis of ["q", "sin_theta_over_lambda", "d_spacing"]) {
                const revision = scan.revision;
                scan.xAxis = axis;
                tryVerify(() => scan.xAxis === axis && scan.revision > revision && scan.pending === 0,
                    8000, "The cached series finishes placement on " + axis);
                checkBudget("Placement on " + axis);
            }

            project.currentBank = 0;
            seriesRecalculated.target = project;
            function afterCalculation(action, description) {
                tryVerify(() => project.readyForEdit() && scan.pending === 0, 8000,
                    "The series is ready before " + description);
                const revision = scan.revision;
                seriesRecalculated.clear();
                action();
                tryVerify(() => seriesRecalculated.count > 0 && scan.revision > revision &&
                    !project.calculating && !project.currentExperiment.pattern.stale && scan.pending === 0,
                    8000, description + " publishes and places the retained series rows");
            }
            const factor = Probe.rows(project.currentExperiment.linkedStructures)[0].scale;
            afterCalculation(() => { factor.value = 2; }, "A phase-scale recalculation");
            compare(factor.value, 2, "The recalculation kept the authored phase scale");
            checkBudget("Phase-scale recalculation");

            compare(scan.backgroundAvailable, false, "The cache has no background column before adding the first points");
            for (const [id, position, intensity] of [["left", 1013, 5], ["right", 4013, 9]])
                afterCalculation(() => {
                    const edit = project.currentExperiment.background.changeDefined("add", id, position, intensity, false);
                    verify(edit.applied, "The ordinary manual background edit accepts " + id + ": " + edit.message);
                }, "Adding the " + id + " background point");
            tryCompare(scan, "backgroundAvailable", true, 8000,
                "The settled cache now carries the newly published single-bank background");
            checkBudget("New background");
            compare(overBudget, [], "Each settled projection and calculation stays within the 64 MiB cache budget");

            Probe.requestSeriesRows(scan, 0, 1);
            tryVerify(() => scan.pending === 0 && Probe.seriesBreakAt(scan, 0, 2.5), 8000,
                "Revisiting the first row after cache pressure still separates the two measured stretches");
            Probe.requestSeriesRows(scan, 0, 0);
            const layer = reductionPlot(scan, "map", [1, 4]);
            verify(reductionInk(sampleReduction(layer, 1.5)) > 0.1 && reductionInk(sampleReduction(layer, 3.5)) > 0.1,
                "The revisited row still draws fitted observations on both sides");
            compare(reductionInk(sampleReduction(layer, 2.5)), 0, "The real Map draws no interpolation across the surviving break");
        }

        function test_series_exclusion_breaks_the_drawn_gap(data) {
            const inner = data.merged ? [[2.4, 90], [2.6, 100]] : [];
            const a = [[1, 1], [2, 15], ...inner, [3, 65], [4, 250]];
            const b = [[1.7, 40], [3.3, 50]];
            const project = reductionProject([a, b], [[[2.35, 2.65]], [[1.6, 3.4]]]);
            const scan = project.scanViews;
            scan.rowsExperiment = data.merged ? -1 : 0;
            const layer = reductionPlot(scan, data.mode, [1, 4]);
            const at = x => {
                const sample = sampleReduction(layer, x);
                return data.mode === "map" ? reductionInk(sample) : sample;
            };
            verify(at(1.5) > 0.2 && at(3.5) > 0.2,
                "Fitted observations on both sides produce an actual drawn reduction");
            compare(at(2.5), 0, "Excluded coverage cannot interpolate a Map column or connect the Stacked trace");
        }

        function test_subpixel_dead_channel_preserves_the_drawn_peak_data() {
            return ["map", "stacked"].map(mode => ({tag: mode, mode}));
        }

        function test_subpixel_dead_channel_preserves_the_drawn_peak(data) {
            const peak = 2.005, dead = peak + 0.00499;
            function check(padding, requirement) {
                cleanup();
                const project = reductionProject([[[1, 1], [peak, 250], ...padding, [3, 65], [5, 1]]], [], false);
                const scan = project.scanViews;
                tryCompare(scan, "dAvailable", true, 8000, "The measured chart can project the authored TOF grid");
                scan.xAxis = "d_spacing";
                const layer = reductionPlot(scan, data.mode, [1, 5]);
                if (data.mode === "map")
                    mapCount(layer, peak, 250, 1, 250, requirement);
                else
                    verify(sampleReduction(layer, peak, 1, 2) > 0.2, requirement);
            }
            check([], "The clean control paints the authored peak");
            check([[dead, 900, 0]], "The actual drawing retains a measured peak half a pixel from a dead channel");
        }

        function test_projected_colour_ignores_unplaceable_peak_data() {
            const rows = [];
            for (const axis of ["d_spacing", "q", "sin_theta_over_lambda"])
                for (const mode of ["map", "stacked"])
                    rows.push({tag: axis + "-" + mode, axis, mode});
            return rows;
        }

        function test_projected_colour_ignores_unplaceable_peak(data) {
            const convert = d => data.axis === "d_spacing" ? d : data.axis === "q" ? 2 * Math.PI / d : 0.5 / d;
            const peak = convert(2), edges = [convert(1), convert(5)].sort((a, b) => a - b);
            function check(padding, requirement) {
                cleanup();
                const project = reductionProject([[...padding, [1, 1], [2, 250], [3, 80], [5, 1]]], [], false);
                const scan = project.scanViews;
                tryCompare(scan, "dAvailable", true, 8000, "The measured chart can project the authored TOF grid");
                scan.xAxis = data.axis;
                const layer = reductionPlot(scan, data.mode, edges, false);
                if (data.mode === "map")
                    mapCount(layer, peak, 250, 1, 250, requirement);
                else
                    verify(sampleReduction(layer, peak, 1, 3) > 0.2, requirement);
                compare(layer.displayMax, 250, "The projected intensity scale is set by the largest drawable count");
            }
            check([], "The unpadded control paints the authored peak at the expected scale");
            check([[0, 30000, 0]], "An unplaceable dead count does not change the actual projected peak colour or height");
        }

        function test_dead_counts_do_not_change_banked_series_units_data() {
            return [{tag: "same-unit", factor: 1}, {tag: "per-ms-to-per-us", factor: 1000}];
        }

        function test_dead_counts_do_not_change_banked_series_units(data) {
            const reference = "knowledge/verification/fullprof/pd-neut-tof_ncaf-wish/fixed.pcr";
            const root = SettingsProof.emptyDirectory();
            verify(SettingsProof.write(root, "fixed.pcr", SettingsProof.repoText(reference)),
                "The test imports the real five-bank FullProf control with private observations");
            const centres = [12001, 12003, 12005, 12007, 12009];
            const held = [2000, 4000, 6000, 8000, 10000];
            const angles = [27.081, 58.330, 90, 121.660, 152.827];
            const importedRows = centres.map((x, i) => [x, held[i], 20]);
            const fullprofRows = "# 2theta-or-TOF intensity sigma\n".repeat(6)
                + importedRows.map(row => row.join(" ")).join("\n") + "\n";
            const files = [];
            // Dev omitted the zero-uncertainty row. The surviving counts are linear, so joining
            // them across the middle channel leaves an integral of 48000 / factor in each bank.
            const incomingRows = centres.map((x, i) => [x, i === 2 ? 2000000 : held[i] / data.factor, i === 2 ? 0 : 1]);
            const records = incomingRows.map(([x, count, sigma]) => [x - 1, 2 * count, 2 * sigma].join(" "));
            records.push("12010 0 0"); // The last RALF record closes the preceding bin.
            for (const [index, angle] of angles.entries()) {
                verify(SettingsProof.write(root, "fixed_" + (index + 1) + ".dat", fullprofRows),
                    "The FullProf companion contains the authored held counts for each bank");
                for (const run of [1001, 1002]) {
                    const path = run + "-" + (index + 1) + ".gss";
                    const geometry = "# Total flight path 42.0m, tth " + angle.toFixed(3) + "deg, DIFC 1000.0\n";
                    const contents = "title\n" + geometry + "BANK 1 6 6 RALF 384000 64 384000 0.00016667 FXYE\n"
                        + records.join("\n") + "\n";
                    verify(SettingsProof.write(root, path, contents),
                        "Each incoming bank has the same measured counts and a large explicitly unmeasured channel");
                    files.push(Qt.resolvedUrl(root + "/" + path));
                }
            }
            verify(Session.openProject(Qt.resolvedUrl(root + "/fixed.pcr")),
                "The production session imports the authored FullProf control and companions: " + Session.lastError);
            const project = Session.project;
            verify(Session.needsSaveAs, "The imported FullProf model is unsaved in the native format");
            compare(project.experiments.count, angles.length,
                "The FullProf control opens with all five detector patterns");
            tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
                "The five imported banks are ready for a replacement series");
            const measured = () => Probe.rows(project.currentExperiment.pattern)
                .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
            const model = () => {
                const phase = project.currentExperiment.linkedStructures.item(0, "scale");
                const background = project.currentExperiment.background.item(0, "intensity");
                verify(phase && background && [phase.value, background.value].every(value => Number.isFinite(value) && value > 0),
                    "Each bank exposes a positive phase scale and manual background");
                return [phase.value, background.value];
            };
            const before = [...angles.keys()].map(bank => {
                project.currentExperimentIndex = bank;
                compare(project.currentExperimentIndex, bank, "The snapshot selects the imported FullProf experiment by its index");
                compare(measured(), importedRows, "Each FullProf bank imports the held observations unchanged");
                return model();
            });
            seriesLoadSettled.target = project;
            seriesLoadSettled.clear();
            replaceMeasuredBank(project, () => project.loadSeriesOfJointFits(project.currentExperiment, files, true));
            tryCompare(seriesLoadSettled, "count", 1, 8000, "The banked load publishes one settled receipt");
            compare(seriesLoadSettled.signalArguments[0][1], true,
                "The replacement series was installed: " + project.lastError);
            verify(project.series, "The imported FullProf model now holds the authored banked series");
            for (const bank of angles.keys()) {
                project.currentBank = bank;
                compare(project.currentBank, bank, "The comparison selects each bank of the loaded series");
                compare(measured(), incomingRows, "The observed rows retain the unmeasured detector channel and its zero uncertainty");
                const after = model();
                for (const [index, value] of before[bank].entries())
                    fuzzyCompare(after[index] * data.factor, value, value * 1e-9,
                        "The measured GSAS rows determine the dev unit conversion for the held model in bank " + (bank + 1));
            }
        }

        function test_fullprof_xydata_zero_weight_banked_data() {
            return [
                {tag: "excluded-import", exclude: true, reopen: false},
                {tag: "excluded-reopen", exclude: true, reopen: true},
                {tag: "outside-exclusion", exclude: false, positive: false},
                {tag: "all-positive", positive: true}
            ];
        }

        function test_fullprof_xydata_zero_weight_banked(data) {
            const root = SettingsProof.emptyDirectory();
            let control = SettingsProof.repoText("knowledge/verification/fullprof/pd-neut-tof_ncaf-wish/fixed.pcr");
            verify(control.includes("37.07941"), "The authored first-bank scale is based on the real PCR field");
            control = control.replace("37.07941", "40.00000");
            if (data.exclude) {
                verify(control.includes("-1   9  36   0") && control.includes("0 !Number of refined parameters"),
                    "The real WISH control has no first-bank exclusion before adding the authored interval");
                control = control.replace("-1   9  36   0", "-1   9  36   1")
                    .replace("0 !Number of refined parameters", "! Excluded regions for Pattern# 1\n12009.75 12010.25\n0 !Number of refined parameters");
            }
            verify(SettingsProof.write(root, "fixed.pcr", control), "A real TOF PCR uses its five XYDATA companions");
            const grid = Array.from({length: 21}, (_, i) => 12000 + i);
            const angles = [27.081, 58.330, 90, 121.660, 152.827];
            const expected = grid.map(x => x === 12010 && !data.positive ? [x, 19981, 0] : [x, 1, data.positive ? 2 : 1]);
            const heldText = expected.map(([x, count, sigma]) =>
                data.positive || x === 12010 ? [x, count, sigma].join(" ") : [x, count].join(" ")
            ).join("\n") + "\n";
            const incoming = grid.map(x => [x, 1, 1]);
            const records = incoming.map(([x, count, sigma]) => [x - 0.5, count, sigma].join(" "));
            records.push("12020.5 0 0");
            // FullProf reads no point from the first six lines of such a file.
            const heading = "! heading\n".repeat(5);
            const files = [];
            for (const [bank, angle] of angles.entries()) {
                const companion = bank === 0 ? heldText : incoming.map(row => row.join(" ")).join("\n") + "\n";
                verify(SettingsProof.write(root, "fixed_" + (bank + 1) + ".dat", "XYDATA\n" + heading + companion),
                    "Each companion contains actual XYDATA with the independently authored column counts");
                for (const run of [1001, 1002]) {
                    const path = run + "-" + (bank + 1) + ".gss";
                    verify(SettingsProof.write(root, path,
                        "Title\n# Total flight path 42.0m, tth " + angle.toFixed(3) + "deg, DIFC 1000.0\n"
                        + "BANK 1 22 22 RALF 383984 32 383984 0.0000833 FXYE\n" + records.join("\n") + "\n"),
                        "The same-unit GSAS replacement has fully measured one-microsecond bins");
                    files.push(Qt.resolvedUrl(root + "/" + path));
                }
            }
            verify(Session.openProject(Qt.resolvedUrl(root + "/fixed.pcr")),
                "The production FullProf importer retains an explicit zero beside measured rows: " + Session.lastError);
            let project = Session.project;
            const held = [];
            const rows = () => Probe.rows(project.currentExperiment.pattern);
            const observations = () => rows().map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
            const model = () => {
                const values = [project.currentExperiment.linkedStructures.item(0, "scale")?.value,
                    project.currentExperiment.background.item(0, "intensity")?.value];
                verify(values.every(value => Number.isFinite(value) && value > 0), "The bank has finite nonzero scale and manual background");
                return values;
            };
            function capture(phase) {
                compare(project.experiments.count, angles.length, "All five calibrated banks are present at " + phase);
                project.currentExperimentIndex = 0;
                tryVerify(() => !project.calculating && project.readyForEdit() && rows().some(row => row.calcStatus === "incl"),
                    8000, "The imported bank publishes its observations and calculation at " + phase);
                const dead = rows().find(row => row.x === 12010);
                const next = rows().find(row => row.x === 12011);
                verify(dead !== undefined && next !== undefined, "The target and its measured neighbour reach the pattern at " + phase);
                const regions = Probe.rows(project.currentExperiment.excludedRegions);
                compare(regions.length, data.exclude ? 1 : 0,
                    "Only the authored PCR exclusion is stored as a region at " + phase);
                if (data.exclude)
                    verify(regions[0].start <= 12010 && regions[0].end >= 12010,
                        "The stored PCR interval covers the held channel at " + phase);
                const unmeasured = rows().filter(row => row.unmeasured).map(row => row.x);
                held.push([phase, observations(), [dead.calcStatus, Number.isFinite(dead.intensityCalc), Number.isFinite(dead.residual)],
                    [next.calcStatus, Number.isFinite(next.intensityCalc)], model(), unmeasured]);
            }
            capture("FullProf import");
            compare(model(), [40, 210], "The first bank starts with the authored scale and manual background");
            if (data.reopen) {
                const native = Qt.resolvedUrl(root + "/saved-native");
                verify(Session.saveAs(native), "The ordinary Save As writes a native project: " + Session.lastError);
                Session.closeProject();
                verify(SettingsProof.remove(root, "fixed_1.dat"), "Native reopen must use its saved observations after the original companion is removed");
                verify(Session.openProject(native), "The saved native project opens through the ordinary entry point: " + Session.lastError);
                project = Session.project;
                capture("native reopen");
            }
            const before = model();
            project.askDataLoadOptions = true;
            seriesLoadSettled.target = project;
            seriesLoadSettled.clear();
            replaceMeasuredBank(project, () => project.loadSeriesOfJointFits(project.currentExperiment, files, true));
            tryVerify(() => project.dataLoadQuestion.active || seriesLoadSettled.count > 0, 8000,
                "The replacement settles or presents its optional estimates");
            if (project.dataLoadQuestion.active) {
                const essentials = project.dataLoadQuestion.essentials.filter(value => value.source === "" && value.present)
                    .map(value => project.dataLoadAnswer(value.item, value.value));
                verify(project.applyDataLoad(essentials, false, false, false, true), "The banked replacement keeps manual model settings");
            }
            tryCompare(seriesLoadSettled, "count", 1, 8000, "The banked replacement settles once");
            compare(seriesLoadSettled.signalArguments[0][1], true, "The replacement files are admitted: " + project.lastError);
            verify(project.series, "The same-unit data are installed as a banked series");
            project.currentBank = 0;
            compare(observations(), incoming, "The replacement contains every authored measured GSAS row");
            compare(model(), before, "The same-unit replacement leaves scale and manual background unchanged");
            for (const [phase, measured, status, neighbour, savedModel, unmeasured] of held) {
                compare(measured, expected, "The original counts and supplied uncertainties are preserved at " + phase);
                compare(unmeasured, data.positive ? [] : [12010],
                    "The supplied zero uncertainty marks the observed row unmeasured at " + phase);
                compare(status, data.positive ? ["incl", true, true] : ["excl", false, false],
                    "Only a measured target publishes a calculation and residual at " + phase);
                compare(neighbour, ["incl", true], "The measured neighbour remains in the fitted pattern at " + phase);
                compare(savedModel, before, "Import and native persistence keep the same scale and background at " + phase);
            }
        }

        function test_held_unmeasured_gap_does_not_change_banked_series_units_data() {
            return [
                {tag: "positive-count-window", window: [10001, 11999], band: [10001, 11999], count: 1},
                {tag: "mixed-count-window", window: [10001, 11999], band: [10950, 11049], count: 60000},
                {tag: "legacy-populations"}
            ];
        }

        function test_held_unmeasured_gap_does_not_change_banked_series_units(data) {
            if (data.window) {
                const outcome = loadBankedUnmeasuredWindow(data, 1);
                compare(outcome.devDivides, false, "Dev's admitted rows keep the model for this same-unit window");
                compare(outcome.after, outcome.before,
                    "A held measurement gap cannot change the phase scale or manual background of same-unit data");
                return;
            }
            const windows = [
                {tag: "zero", window: [10001, 10004], band: [10002, 10003], count: 0},
                {tag: "small", window: [10300, 10400], band: [10330, 10337], count: 4},
                {tag: "large", window: [10001, 11999], band: [10800, 10919], count: 55000}
            ];
            const decisions = [], unwanted = [];
            for (const window of windows) {
                for (const factor of [1, 1000]) {
                    const outcome = loadBankedUnmeasuredWindow(window, factor);
                    const unchanged = outcome.after.every((value, i) => value === outcome.before[i]);
                    const divided = outcome.after.every((value, i) => value === outcome.before[i] / 1000);
                    verify(unchanged || divided,
                        "The two model values stay fixed or are both divided by 1000 for " + window.tag + ", factor " + factor);
                    decisions.push(outcome.devDivides);
                    if (!outcome.devDivides && !unchanged)
                        unwanted.push({band: window.tag, factor, devRatio: outcome.devRatio, after: outcome.after});
                    Session.closeProject();
                }
            }
            verify(decisions.includes(true) && decisions.includes(false),
                "The authored family exercises both legacy conversion decisions");
            compare(unwanted, [], "The branch never divides the model where dev's admitted rows leave it unchanged: "
                + JSON.stringify(unwanted));
        }

        function loadBankedUnmeasuredWindow(data, factor) {
            const root = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-tof_ncaf-wish"));
            // One point has its own uncertainty: one value in every row says that nobody measured them (ADR-0126).
            const uncertainty = tof => tof === 10000 ? 2 : 1;
            const held = Array.from({length: 2021}, (_, i) => {
                const tof = 9990 + i;
                if (tof >= data.window[0] && tof <= data.window[1])
                    return [tof, tof >= data.band[0] && tof <= data.band[1] ? data.count : 0, 0];
                return [tof, tof === 10000 ? 10000 : 1, uncertainty(tof)];
            });
            const incoming = held.map(([tof]) => [tof, (tof === 10000 ? 10000 : 1) / factor, uncertainty(tof)]);
            // Dev's Bragg reader admitted positive counts and floored their supplied zeros.
            // Its area rule joins consecutive admitted points inside the common range.
            const devRows = held.filter(([, count]) => count > 0);
            const low = Math.max(devRows[0][0], incoming[0][0]);
            const high = Math.min(devRows[devRows.length - 1][0], incoming[incoming.length - 1][0]);
            const area = rows => rows.slice(1).reduce((sum, [x, y], i) => {
                const [previousX, previousY] = rows[i];
                return previousX >= low && x <= high ? sum + (x - previousX) * (y + previousY) / 2 : sum;
            }, 0);
            const devRatio = area(devRows) / area(incoming);
            const devDivides = Math.abs(Math.log10(devRatio / 1000)) <= 0.5;
            const outcome = loadBankedUnitRows(root, held, held, incoming);
            return {before: outcome.before, after: outcome.after, devDivides, devRatio};
        }

        function test_held_duplicate_keeps_the_banked_model_data() {
            // The measured rows all state 1, so nobody measured it: each takes the square root of its count (ADR-0126).
            const root19981 = Math.sqrt(19981);
            return [
                {tag: "plain", duplicate: [[12010, 1, 0], [12010, 19981, 1]], kept: [12010, 19981, root19981]},
                {tag: "nexus", duplicate: [[12010, 1, 0], [12010, 19981, 1]], kept: [12010, 19981, root19981]},
                {tag: "copy-reopen", duplicate: [[12010, 1, 0], [12010, 19981, 1]], kept: [12010, 19981, root19981]},
                {tag: "zero-first", duplicate: [[12010, 0, 0], [12010, 41, 2]], kept: [12010, 41, 2]},
                {tag: "measured-first", duplicate: [[12010, 41, 2], [12010, 1, 0]], kept: [12010, 41, 2]}
            ];
        }

        function test_held_duplicate_keeps_the_banked_model(data) {
            const root = SettingsProof.copyProject(FixedExamples.fixtureSource("pd-neut-tof_ncaf-wish"));
            // The new data hold the kept count once, so only a wrong choice between the two rows changes the model:
            // the area would differ a thousandfold for the first three.
            const incoming = Array.from({length: 21}, (_, i) => i === 10 && data.kept[1] === 19981 ? data.kept : [12000 + i, 1, 1]);
            const held = [...incoming.slice(0, 10), ...data.duplicate, ...incoming.slice(11)];
            const expected = [...incoming.slice(0, 10), data.kept, ...incoming.slice(11)];
            const nexus = data.tag === "nexus"
                ? ApplicationInfo.localPath(Probe.repoUrl("tests/fixtures/gsas_measured/held-duplicate.nxs")) : "";
            // The measured count of 19981 gives both an area of 20000; its placeholder would give the held data 20.
            // The other two orders retain a count of 41 for an area of 60. The incoming area is 20.
            const outcome = loadBankedUnitRows(root, held, expected, incoming,
                {nexus, copy: data.tag === "copy-reopen", checkMembership: true});
            compare(outcome.after, outcome.before,
                "A same-unit replacement leaves the scale and manual background unchanged for the retained count");
            const expectedRows = expected.map(([x, count, sigma]) =>
                [x, count, sigma, sigma > 0 ? "incl" : "excl", sigma > 0, sigma > 0]);
            for (const [phase, rows] of outcome.heldStates)
                compare(rows, expectedRows,
                    "At " + phase + " the first measured row of a repeated position is shown and enters the fitted pattern");
        }

        function loadBankedUnitRows(root, held, heldObservations, incoming, options = {}) {
            const nexus = options.nexus || "";
            const angles = [27.081, 58.330, 90, 121.660, 152.827];
            const filename = nexus ? "held-duplicate.nxs" : "held-pattern.xye";
            const heldFolder = options.copy ? SettingsProof.emptyDirectory() : root;
            const incomingFolder = options.copy ? SettingsProof.emptyDirectory() : root;
            if (!nexus)
                verify(SettingsProof.write(heldFolder, filename, held.map(row => row.join(" ")).join("\n") + "\n"),
                    "The TOF source contains the independently authored held rows");
            const experimentFile = "experiments/wish.edi";
            const definition = SettingsProof.text(root, experimentFile);
            const firstData = definition.indexOf("\nloop_\n_data.time_of_flight\n");
            const secondBank = definition.indexOf("\ndata_wish_2_9\n");
            verify(firstData > 0 && secondBank > firstData,
                "The WISH fixture has a first embedded pattern before its second detector bank");
            if (!options.copy)
                verify(SettingsProof.write(root, experimentFile, definition.slice(0, firstData)
                    + "\n_data_source.file_name " + filename + "\n_data_source.path " + JSON.stringify(nexus || filename) + "\n"
                    + definition.slice(secondBank)),
                    "The first bank reads the linked file while retaining its calibrated model");
            const records = incoming.map(([tof, count, sigma]) => [(tof - 0.5).toFixed(1), count, sigma].join(" "));
            records.push((incoming[incoming.length - 1][0] + 0.5) + " 0 0");
            const ticks = (incoming[0][0] - 0.5) * 32;
            const files = [];
            for (const [bank, angle] of angles.entries()) {
                for (const run of [1001, 1002]) {
                    const path = run + "-" + (bank + 1) + ".gss";
                    const geometry = "# Total flight path 42.0m, tth " + angle.toFixed(3) + "deg, DIFC 1000.0\n";
                    verify(SettingsProof.write(incomingFolder, path, "title\n" + geometry
                        + ["BANK", 1, records.length, records.length, "RALF", ticks, 32, ticks, 0.0001, "FXYE"].join(" ") + "\n"
                        + records.join("\n") + "\n"),
                        "Each incoming bank is fully measured on the same one-microsecond grid");
                    files.push(Qt.resolvedUrl(incomingFolder + "/" + path));
                }
            }
            verify(Session.openProject(root), "The calibrated WISH project opens for the banked replacement");
            let project = Session.project;
            compare(project.experiments.count, angles.length, "The project contains all calibrated detector banks");
            tryVerify(() => !project.calculating && project.readyForEdit(), 8000,
                "The five calibrated banks finish calculating before the series is installed");
            const heldAngles = angles.map((_, bank) => {
                project.currentExperimentIndex = bank;
                return project.currentExperiment.instrument.parameterNamed("setup_twotheta_bank")?.value;
            });
            compare(heldAngles, angles, "Every bank starts with its authored detector angle");
            project.currentExperimentIndex = 0;
            const observations = () => Probe.rows(project.currentExperiment.pattern)
                .map(row => [row.x, row.intensityMeas, row.intensityMeasSu]);
            const heldStates = [];
            function keepLoadSettings() {
                const essentials = project.dataLoadQuestion.essentials
                    .filter(value => value.source === "" && value.present)
                    .map(value => project.dataLoadAnswer(value.item, value.value));
                verify(project.applyDataLoad(essentials, false, false, false, true),
                    "Copy admits the rows while the optional estimates leave the model alone");
            }
            function capture(phase) {
                tryVerify(() => !project.calculating && project.readyForEdit() &&
                    project.currentExperiment.pattern.count === heldObservations.length &&
                    Probe.rows(project.currentExperiment.pattern).some(row => row.calcStatus === "incl"),
                    8000, "The held bank publishes its calculated membership at " + phase);
                heldStates.push([phase, Probe.rows(project.currentExperiment.pattern).map(row =>
                    [row.x, row.intensityMeas, row.intensityMeasSu, row.calcStatus,
                        Number.isFinite(row.intensityCalc), Number.isFinite(row.residual)])]);
            }
            if (options.copy) {
                project.askDataLoadOptions = true;
                seriesLoadSettled.target = project;
                seriesLoadSettled.clear();
                replaceMeasuredBank(project, () => project.loadDataInto(project.currentExperiment, Qt.resolvedUrl(heldFolder + "/" + filename)));
                tryVerify(() => project.dataLoadQuestion.active, 8000, "Load data offers its ordinary Copy option");
                keepLoadSettings();
                tryCompare(seriesLoadSettled, "count", 1, 8000, "The held bank copy settles once");
                compare(seriesLoadSettled.signalArguments[0][1], true, "The ordinary copy admits the held file");
                capture("copy");
                const saved = Session.save();
                verify(saved || Session.saveGoesOn(), "Ordinary Save writes the copied observations: " + Session.lastError);
                tryVerify(() => !Session.saveGoesOn() && !project.modified, 8000, "Save finishes writing the embedded data");
                const bankName = "data_" + project.currentExperiment.name;
                const savedBanks = [];
                for (const file of Object.keys(SettingsProof.projectBytes(root))) {
                    if (file.startsWith("experiments/") && file.endsWith(".edi"))
                        savedBanks.push(...SettingsProof.text(root, file).split(/\n(?=data_)/));
                }
                const savedBank = savedBanks.find(block => block.split("\n")[0].trim() === bankName);
                verify(savedBank !== undefined && savedBank.includes("_data.time_of_flight") && !savedBank.includes("_data_source.path"),
                    "The saved first bank embeds the observations without a link");
                Session.closeProject();
                verify(SettingsProof.remove(heldFolder, filename), "The saved copy must reopen without its original file");
                verify(Session.openProject(root), "The copied bank opens again from the native project file");
                project = Session.project;
                project.currentExperimentIndex = 0;
                capture("reopen");
                project.askDataLoadOptions = true;
            } else if (options.checkMembership) {
                capture("linked open");
            } else {
                compare(observations(), heldObservations, "The held pattern shows all authored counts and uncertainties");
            }
            const model = () => {
                const phase = project.currentExperiment.linkedStructures.item(0, "scale");
                const background = project.currentExperiment.background.item(0, "intensity");
                verify(phase && background && [phase.value, background.value].every(value => Number.isFinite(value) && value > 0),
                    "The affected bank has a positive phase scale and manual background");
                return [phase.value, background.value];
            };
            const before = model();
            compare(before, [40, 210], "The first WISH bank starts with its saved scale and manual background");
            seriesLoadSettled.target = project;
            seriesLoadSettled.clear();
            replaceMeasuredBank(project, () => project.loadSeriesOfJointFits(project.currentExperiment, files, true));
            tryVerify(() => seriesLoadSettled.count > 0 || project.dataLoadQuestion.active, 15000,
                "The banked load reaches a terminal result or offers its optional estimates");
            if (project.dataLoadQuestion.active)
                keepLoadSettings();
            tryCompare(seriesLoadSettled, "count", 1, 15000, "The banked load settles once");
            compare(seriesLoadSettled.signalArguments[0][1], true, "The banked load succeeds: " + project.lastError);
            verify(project.series, "The new datasets are installed as a banked series");
            project.currentBank = 0;
            compare(project.currentBank, 0, "The post-load comparison selects the same detector bank");
            compare(observations(), incoming, "All incoming measured observations are retained, including both parts of the formerly dead window");
            return {before, after: model(), heldStates};
        }

        function openTofMembership(series) {
            Preferences.resetToDefaults();
            Preferences.patternYScale = "linear";
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project"));
            Input.measuredTofMembership(SettingsProof, root, series);
            verify(Session.openProject(root), "The scan view opens the authored linear TOF fixture");
            chart = factory.createObject(surface, {project: Session.project, mode: "map"});
            const scan = Session.project.scanViews;
            ready(scan);
            compare(scan.count, 2, "Both independently authored scan files or series points reach the chart");
            return scan;
        }

        function test_projected_tof_scan_keeps_first_measured_point_data() {
            return [
                {tag: "d", axis: "d_spacing"},
                {tag: "q", axis: "q"},
                {tag: "sin-theta-over-lambda", axis: "sin_theta_over_lambda"}
            ];
        }
        function test_projected_tof_scan_keeps_first_measured_point(data) {
            const scan = openTofMembership(false);
            verify(!scan.series, "The padded TOF fixture uses the ordinary sequential scan view");
            tryCompare(scan, "dAvailable", true, 8000, "The template publishes its physical conversion");
            Session.project.patternXAxis = data.axis;
            tryCompare(scan, "xAxis", data.axis, 2000, "The production scan uses the chosen projected axis");
            const button = excludedButton(chart);
            verify(button !== undefined, "The projected scan exposes the included-only control");
            if (!button.checked)
                mouseClick(button);
            tryCompare(scan, "includedOnly", true, 2000, "The scan view displays included observations only");
            const limits = data.axis === "d_spacing" ? [1, 5]
                         : data.axis === "q" ? [2 * Math.PI / 5, 2 * Math.PI] : [1 / 10, 1 / 2];
            tryVerify(() => Math.abs(scan.xMin - limits[0]) < 1e-8 && Math.abs(scan.xMax - limits[1]) < 1e-8,
                      3000, "The included range retains both measured endpoints on the projected axis");
            tryCompare(named("layer"), "displayMax", 123, 3000,
                       "The first measured row remains the visible peak and the larger dead row is absent");
        }

        function test_combined_tof_series_respects_bank_local_exclusions() {
            const scan = openTofMembership(true);
            verify(scan.series, "The two banks are read as one series of joint points");
            compare(scan.seriesExperiments.length, 2, "The merged view has both authored banks");
            scan.rowsExperiment = -1;
            tryCompare(scan, "rowsExperiment", -1, 5000, "The series displays both banks together");
            const layer = named("layer"), button = excludedButton(chart);
            verify(button !== undefined, "The combined series exposes the included-only control");
            if (button.checked)
                mouseClick(button);
            tryCompare(layer, "displayMax", 900, 3000,
                       "The full view shows the authored-excluded 900-count row at the shared d");
            mouseClick(button);
            tryCompare(scan, "includedOnly", true, 2000, "Included-only applies to the combined banks");
            tryCompare(layer, "displayMax", 300, 3000,
                       "Only the other bank's measured 300-count row survives at that same d");
        }

        function test_tof_x_labels_never_touch_data() {
            return test_current_row_tracks_async_coordinates_data();
        }
        function test_tof_x_labels_never_touch(data) {
            const root = SettingsProof.copyProject(ExampleRoots.fixedUrl("pd-neut-tof_ferrite-austenite-beer_joint/project"));
            Input.joint(SettingsProof, root, false, "tof-wide");
            verify(Session.openProject(root), "TOF label spacing opens independently authored six-digit native coordinates");
            Preferences.resetToDefaults();
            chart = factory.createObject(surface, {
                project: Session.project,
                mode: data.mode
            });
            ready(Session.project.scanViews);
            for (const width of [1100, 640, 420]) {
                chart.width = width;
                chart.zoomX = [];
                for (const zoom of [false, true]) {
                    if (zoom) {
                        const pointer = named("pointer");
                        mouseDrag(pointer, pointer.width * .23, pointer.height * .2, pointer.width * .47, pointer.height * .6, Qt.LeftButton);
                    }
                    surface.Window.window.update();
                    verify(waitForRendering(chart), "The TOF axis redraws its tick labels after resizing and real zoom input");
                    const layer = named("layer"), axes = named("axes"), origin = layer.mapToItem(chart, 0, 0);
                    const labels = Render.texts(axes).filter(item => item.visible && /^[−+-]?\d+(?:[.,]\d+)*(?:(?:[eE][−+-]?\d+)|(?:×10[⁻⁺]?[⁰¹²³⁴⁵⁶⁷⁸⁹]+))?$/.test(item.text.trim())).map(item => {
                        const p = item.mapToItem(chart, 0, 0);
                        return {
                            item,
                            left: p.x,
                            right: p.x + item.width,
                            top: p.y
                        };
                    }).filter(box => box.top >= origin.y + layer.height - 1 && box.left + box.item.width / 2 >= origin.x - 1 && box.left + box.item.width / 2 <= origin.x + layer.width + 1).sort((a, b) => a.left - b.left);
                    verify(labels.length >= 2, "A nonempty TOF axis retains at least two actual readable numeric ticks");
                    for (let i = 1; i < labels.length; ++i)
                        verify(labels[i].left - labels[i - 1].right >= 1, "Every adjacent pair of rendered TOF x tick labels keeps visible space at each chart width and zoom");
                }
            }
        }
        function test_row_label_thinning_data() {
            const cases = [];
            for (const mode of ["stacked", "map"])
                for (const kind of (mode === "stacked" ? ["file", "datablock", "value"] : ["file", "datablock"]))
                    cases.push({
                        tag: mode + "-" + kind,
                        mode,
                        kind
                    });
            return cases;
        }
        function test_row_label_thinning(data) {
            const joint = data.kind === "datablock", root = SettingsProof.copyProject(Probe.repoUrl(joint ? ExampleRoots.fixed("pd-neut-tof_ferrite-austenite-beer_joint/project") : "tests/fixtures/scan_template/project"));
            const count = Input.dense(SettingsProof, root, joint);
            verify(Session.openProject(root), "Dense row-label acceptance opens independently generated files or datablocks");
            chart = factory.createObject(surface, {
                project: Session.project,
                mode: data.mode,
                height: 500
            });
            const scan = Session.project.scanViews;
            if (data.mode === "stacked") {
                Preferences.chartHighlightSelected = false;
                chart.shown = true;
                const layer = named("layer");
                tryVerify(() => scan.pending === 0 && scan.failed === 0 &&
                    layer.drawnDatasetCount > 2 && scan.loaded >= layer.drawnDatasetCount, 8000,
                    "All curves requested by the dense Stacked view finish reading");
                settledFrame(chart, "The demand-loaded dense curves have a completed frame");
            } else {
                ready(scan);
            }
            compare(scan.count, count, "The dense actor has every independently generated dataset");
            const selector = axisControl("y");
            let choice = -1;
            for (let i = 0; i < selector.count; ++i)
                if (data.kind === "value" ? /temperature/i.test(selector.textAt(i)) : selector.textAt(i) === (joint ? "Datablock" : "File"))
                    choice = i;
            verify(choice >= 0, "Dense row-label input reaches the real file, datablock or scan-value choice");
            choose(selector, choice);
            function name(i) {
                // Neighbours are seven kelvin apart, so the common label precision is one decimal.
                return data.kind === "value" ? (100 + i * 7 + .345).toFixed(1) + " K" :
                    "row_" + String(i).padStart(3, "0") + (joint ? "" : ".dat");
            }
            function visibleIndices() {
                const labels = rowLabels();
                return Array.from({
                    length: count
                }, (_, i) => i).filter(i => labelFor(labels, name(i)).length === 1);
            }
            let shown = visibleIndices();
            verify(shown.length > 2 && shown.length < count, "Crowded rows thin their labels while retaining a readable spread across the plot");
            const layer = named("layer");
            const selected = Array.from({
                length: count - 8
            }, (_, i) => i + 4).find(i => !shown.includes(i) &&
                (data.mode !== "stacked" || Number.isFinite(layer.valueAt(i, layer.xMin + .01 * (layer.xMax - layer.xMin)))));
            verify(selected !== undefined, "The dense witness chooses a dataset whose label was thinned out");
            const axes = named("axes"), pointer = named("pointer"), row = data.mode === "stacked" ? stackedAt(selected, count, 0) : data.kind === "value" ? 100 + selected * 7 + .345 : selected;
            mouseClick(pointer, pointer.width * (data.mode === "stacked" ? .001 : .5), (axes.axisY.max - row - (data.mode === "stacked" ? 0 : data.kind === "value" ? .7 : .1)) / (axes.axisY.max - axes.axisY.min) * pointer.height);
            tryCompare(Session.project, "currentExperimentIndex", selected, 1000, "Real plot input selects the independently chosen hidden-label dataset");
            verify(waitForRendering(chart), "The selected dense row has a completed frame");
            shown = visibleIndices();
            verify(shown.includes(selected), "Thinning always retains the selected dataset's label");
            selectionLabel(selected);
            const regular = shown.filter(i => i !== selected), gaps = regular.slice(1).map((i, n) => i - regular[n]);
            verify(gaps.length > 0 && Math.max(...gaps) <= 2 * Math.min(...gaps), "Thinned row labels remain evenly spread, allowing the selected-row insertion");
            const labels = rowLabels().map(item => ({
                        top: item.mapToItem(chart, 0, 0).y,
                        bottom: item.mapToItem(chart, 0, item.height).y
                    })).sort((a, b) => a.top - b.top);
            verify(labels.slice(1).every((box, i) => box.top >= labels[i].bottom), "Visible thinned labels do not collide, including the always-kept selected row" + "; expected=each top >= previous bottom; readBoxes=" + JSON.stringify(labels) + " collidingPairs=" + JSON.stringify(labels.slice(1).map((box, i) => ({
                        previous: labels[i],
                        current: box
                    })).filter(pair => pair.current.top < pair.previous.bottom)) + " labelRectangles=" + JSON.stringify(rowLabels().map(item => ({
                        text: item.text,
                        x: item.mapToItem(chart, 0, 0).x,
                        y: item.mapToItem(chart, 0, 0).y,
                        width: item.width,
                        height: item.height
                    }))));
            const step = data.mode === "stacked" ? stackedAt(1, count, 0) - stackedAt(0, count, 0) :
                data.kind === "value" ? 7 : 1;
            const top = (axes.axisY.max - (row + 3 * step)) / (axes.axisY.max - axes.axisY.min) * pointer.height;
            const bottom = (axes.axisY.max - (row - 3 * step)) / (axes.axisY.max - axes.axisY.min) * pointer.height;
            mouseDrag(pointer, pointer.width * .2, top, pointer.width * .6, bottom - top, Qt.LeftButton);
            tryVerify(() => chart.zoomY.length === 2 && layer.yMin === chart.zoomY[0] &&
                layer.yMax === chart.zoomY[1], 3000, "The real drag settles the dense plot to its new vertical range");
            const nearby = [selected - 2, selected - 1, selected, selected + 1, selected + 2];
            tryVerify(() => {
                shown = visibleIndices();
                return nearby.every(i => shown.includes(i));
            }, 2000, "Every independently in-range row label reappears once zoom makes its spacing readable");
            settledFrame(chart, "The zoomed labels appear in a completed frame");
        }

        function test_coincident_dataset_identity_data() {
            const cases = [];
            for (const shape of ["all", "interior", "file"])
                for (const style of ["stepped", "smooth", "stacked"])
                    for (const subject of ["pixels", "selection"])
                        cases.push({
                            tag: shape + "-" + style + "-" + subject,
                            shape,
                            style,
                            subject
                        });
            return cases;
        }
        function test_coincident_dataset_identity(data) {
            Style.Colors.theme = Style.Colors.LightTheme;
            Preferences.resetToDefaults();
            Preferences.patternYScale = "linear";
            Preferences.chartHighlightSelected = false;
            Preferences.scanMapColours = "viridis";
            Approved.setScheme(Preferences, "main");
            const root = SettingsProof.copyProject(Qt.resolvedUrl("../../fixtures/scan_template/project"));
            const fixture = Input.coincident(SettingsProof, root, data.shape === "all");
            verify(Session.openProject(root), "Coincident datasets open through the ordinary project and scan reader");
            const scan = Session.project.scanViews;
            chart = factory.createObject(surface, {
                project: Session.project,
                mode: data.style === "stacked" ? "stacked" : "map"
            });
            ready(scan);
            compare(scan.count, fixture.intensities.length, "Every independently authored coincident dataset is retained");
            compare(scan.failed, 0, "Repeated finite scientific values are valid readable inputs");
            compare(scan.error, "", "Equal extracted values do not conceal a file-read refusal");
            if (data.shape === "file") {
                const selector = axisControl("y");
                let index = -1;
                for (let i = 0; i < selector.count; ++i)
                    if (selector.textAt(i) === "File")
                        index = i;
                verify(index >= 0, "The control reaches explicit file ordering through the real row selector");
                choose(selector, index);
            }
            if (chart.mode === "map") {
                const toggle = interpolationToggle(chart);
                if (toggle.checked !== (data.style === "smooth"))
                    mouseClick(toggle, toggle.width / 2, toggle.height / 2);
            }
            exposeStack();
            const layer = named("layer"), pointer = named("pointer");
            if (chart.mode === "stacked") {
                const axes = named("axes");
                tryVerify(() => axes.axisY.min === chart.zoomY[0] && axes.axisY.max === chart.zoomY[1], 3000,
                    "The Stacked zoom animation has reached its requested axes before sampling pixels");
                surface.Window.window.update();
            }
            verify(waitForRendering(chart), "The independent identity observer captures completed data pixels without the selection border");
            const frame = logicalImage(chart);
            const colours = chart.mode === "stacked" ? Approved.patternColours(SettingsProof, "main", fixture.intensities.length, false).map(rgb) : fixture.intensities.map(level => {
                const sample = samples.find(value => value.index === level);
                return {
                    r: Math.round(sample.rgb[0] * 255) / 255,
                    g: Math.round(sample.rgb[1] * 255) / 255,
                    b: Math.round(sample.rgb[2] * 255) / 255
                };
            });
            function matches(row, y, image) {
                return [.31, .57, .79].every(fraction => {
                    const at = layer.mapToItem(chart, Math.round(layer.width * fraction), y);
                    const pixel = image.pixel(Math.round(at.x), Math.round(at.y));
                    if (chart.mode !== "stacked")
                        return ["r", "g", "b"].every(c => Math.abs(pixel[c] - colours[row][c]) <= 1 / 255);
                    // Stacked strokes are at least one pixel wide at 75% opacity. A horizontal stroke
                    // split across two raster rows covers at least half of one pixel.
                    const coverage = (1 - Math.min(pixel.r, pixel.g, pixel.b)) /
                                     (1 - Math.min(colours[row].r, colours[row].g, colours[row].b));
                    return coverage >= .75 / 2 && ink(pixel, colours[row], chart.colors.chartBackground);
                });
            }
            function locations(row, image) {
                const ys = [];
                for (let y = 4; y < layer.height - 4; ++y)
                    if (matches(row, y, image))
                        ys.push(y);
                return ys;
            }
            if (data.subject === "pixels") {
                const positions = colours.map((_, row) => locations(row, frame));
                for (let row = 0; row < colours.length; ++row)
                    verify(positions[row].length > 0, "Every dataset has its own independent constant-intensity Map pixels or approved Stacked ink, irrespective of coincident-coordinate layout; row=" + row + " level=" + fixture.intensities[row] + " temperatures=" + JSON.stringify(fixture.temperatures) + " pixelRows=" + JSON.stringify(positions));
                return;
            }
            for (let row = 0; row < colours.length; ++row) {
                Session.project.currentExperimentIndex = row;
                selectionLabel(row);
                const own = locations(row, frame);
                verify(own.length > 0, "The selected dataset retains independently identified data pixels beside its bold label");
                Session.project.currentExperimentIndex = (row + 1) % colours.length;
                verify(waitForRendering(chart), "The real-input witness starts with a different selected dataset");
                const target = chart.mode === "stacked" ? locations(row, logicalImage(chart)) : own;
                verify(target.length > 0, "The current painted stroke supplies the click coordinate for the intended dataset");
                const y = target[Math.floor(target.length / 2)];
                const x = chart.mode === "stacked" ? Math.round(layer.width * .57) : layer.width * .57;
                const point = layer.mapToItem(pointer, x, y);
                mouseClick(pointer, point.x, point.y);
                tryCompare(Session.project, "currentExperimentIndex", row, 1000, "Clicking each dataset's Map pixels or Stacked row selects that exact dataset; row=" + row + " level=" + fixture.intensities[row] + " click=" + JSON.stringify([point.x, point.y]));
            }
        }
        function test_failed_middle_map_band_data() {
            return [
                {
                    tag: "stepped",
                    smooth: false
                },
                {
                    tag: "smooth",
                    smooth: true
                }
            ];
        }
        function test_failed_middle_map_band(data) {
            const scan = open("map", "broken");
            ready(scan);
            compare(scan.failed, 1, "Exactly the independently malformed middle dataset is refused");
            compare([scan.rowOf(0), scan.rowOf(1), scan.rowOf(2)], [0, 1, 2], "An unreadable extracted value retains its reserved file-index band");
            const toggle = interpolationToggle(chart);
            if (toggle.checked !== data.smooth)
                mouseClick(toggle, toggle.width / 2, toggle.height / 2);
            verify(waitForRendering(chart), "The failed-middle ownership witness captures the real Map without a selection overlay");
            const layer = named("layer"), axes = named("axes"), frame = logicalImage(chart);
            function pixel(x, y) {
                const at = layer.mapToItem(chart, (x - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width, (axes.axisY.max - y) / (axes.axisY.max - axes.axisY.min) * layer.height);
                return frame.pixel(Math.floor(at.x), Math.floor(at.y));
            }
            for (const y of [.55, .75, 1, 1.25, 1.45])
                for (const x of [25, 55, 85])
                    compare(String(pixel(x, y)), String(chart.colors.chartBackground), "Every interior column of a failed middle dataset's band stays empty in stepped and smooth Map modes");
            for (const y of [0, 2])
                verify(String(pixel(55, y)) !== String(chart.colors.chartBackground), "Both healthy neighbours retain actual Map data beside the refused middle band");
            const texts = Render.texts(chart).map(item => item.text).join(" ");
            verify(texts.includes("all594791.dat"), "Empty-band ownership retains the failed dataset's visible read diagnostic");
        }
        function test_unsampled_and_reduced_excluded_gaps_data() {
            const rows = [];
            for (const mode of ["map", "stacked"])
                for (const kind of ["sparse", "reduced", "subpixel"])
                    for (const falling of [false, true])
                        rows.push({
                            tag: mode + "-" + kind + (falling ? "-d" : ""),
                            mode,
                            kind,
                            falling
                        });
            return rows;
        }
        function test_unsampled_and_reduced_excluded_gaps(data) {
            Preferences.resetToDefaults();
            Preferences.patternYScale = "linear";
            Preferences.scanMapColours = "viridis";
            const root = SettingsProof.copyProject(Probe.repoUrl("tests/fixtures/scan_template/project"));
            const fixture = Input.gap(SettingsProof, root, data.kind !== "sparse", data.kind === "subpixel");
            if (data.mode === "map" && data.kind === "subpixel")
                Preferences.scanMapSmooth = false;
            verify(Session.openProject(root), "The gap actor opens independently authored endpoints and excluded intervals");
            chart = factory.createObject(surface, {
                project: Session.project,
                mode: data.mode
            });
            const scan = Session.project.scanViews;
            ready(scan);
            const button = excludedButton(chart);
            verify(button !== undefined, "Each scan view exposes its ordinary included-only control");
            const layer = named("layer"), axes = named("axes");
            function shown(x) {
                // Exclusion locations follow the same raw-angle point column (ADR-0041).
                return data.falling ? 1.87 / (2 * Math.sin(x * Math.PI / 360)) : x;
            }
            if (data.falling) {
                const selector = axisControl("x");
                tryVerify(() => selector.enabled, 8000, "The actual calculated nontrivial Bragg conversion enables the falling d grid");
                choose(selector, 1);
                tryCompare(scan, "dShown", true, 1000, "Real x-axis input selects the measured pattern's falling d coordinates");
            }
            function waitForRange(x, y) {
                tryVerify(() => (x.length === 0 || (Math.abs(layer.xMin - x[0]) < 1e-8 && Math.abs(layer.xMax - x[1]) < 1e-8)) &&
                    (y.length === 0 || (Math.abs(layer.yMin - y[0]) < 1e-8 && Math.abs(layer.yMax - y[1]) < 1e-8)),
                    3000, "The layer finishes its range animation before a pixel comparison");
            }
            function zoomTo(x, y = []) {
                chart.setZoom(x, y);
                waitForRange(x, y);
            }
            const paddedY = data.mode === "stacked" && data.kind === "subpixel" ? [-.05, 1.05] : [];
            function observeRange() {
                // Range settling can already have painted its frame before QtTest starts listening.
                verify(waitForPolish(chart), "The range and selection finish polishing before the drawing is observed");
                chart.Window.window.update();
                verify(waitForRendering(chart),
                    "Each included-range choice and fine zoom reach the completed production frame");
            }
            function setIncluded(on, restored = null) {
                clickScanToggle(button, on);
                tryCompare(scan, "includedOnly", on, 1000, "Real toolbar input changes the included-only drawing choice");
                if (data.kind === "sparse")
                    zoomTo([shown(12), shown(18)].sort((a, b) => a - b));
                else if (paddedY.length)
                    zoomTo([], paddedY);
                if (restored)
                    waitForRange(restored.x, restored.y);
                observeRange();
            }
            function pixel(image, x, y) {
                const at = layer.mapToItem(chart, x, y);
                const column = Math.floor(at.x), row = Math.floor(at.y);
                verify(column >= 0 && column < image.width && row >= 0 && row < image.height,
                    "The chart witness maps to a pixel inside the captured image");
                const colour = image.pixel(column, row);
                verify(colour !== undefined && colour !== null && Number.isFinite(colour.a),
                    "The chart witness samples a defined colour before comparing drawings");
                return colour;
            }
            setIncluded(false);
            const full = logicalImage(chart);
            const fullRange = {x: [layer.xMin, layer.xMax], y: [layer.yMin, layer.yMax]};
            const gapX = shown(data.kind === "subpixel" ? 14.125 : 15);
            const x = Math.floor((gapX - axes.axisX.min) / (axes.axisX.max - axes.axisX.min) * layer.width);
            function verifyRestored() {
                // The input resets the zoom, but the drawn range is still animating.
                setIncluded(false, fullRange);
                const restored = logicalImage(chart);
                for (const y of [.2, .4, .6, .8])
                    compare(String(pixel(restored, x, Math.floor(layer.height * y))), String(pixel(full, x, Math.floor(layer.height * y))), "Switching back to full range restores the same measured drawing");
            }
            setIncluded(true);
            const included = logicalImage(chart);
            if (data.kind === "subpixel") {
                const inColumn = angle => Math.floor((shown(angle) - layer.xMin) / (layer.xMax - layer.xMin) * layer.width) === x;
                const fitted = fixture.angles.filter(angle => (angle < fixture.limits[0] || angle > fixture.limits[1]) && inColumn(angle));
                if (fitted.length) {
                    if (data.mode === "map") {
                        const colours = JSON.parse(SettingsProof.repoText("tests/fixtures/scan_views/maps.json")).viridis.colours;
                        for (const [row, count] of fixture.intensities.entries()) {
                            const y = (layer.yMax - scan.rowOf(row)) / (layer.yMax - layer.yMin) * layer.height;
                            const actual = pixel(included, x, y);
                            const expected = rgb(colours[Math.round(255 * (count - 64) / (255 - 64))]);
                            verify(["r", "g", "b"].every(channel => Math.abs(actual[channel] - expected[channel]) <= 3 / 255),
                                "The shared Map column paints each row at its own authored intensity");
                        }
                    } else {
                        for (const [row, count] of fixture.intensities.entries()) {
                            // Each row is constant at its own authored count, so its trace
                            // stays at the baseline when its own intensity range is flat.
                            const y = (layer.yMax - stackedAt(row, 3, 0)) / (layer.yMax - layer.yMin) * layer.height;
                            verify(y >= 2 && y < layer.height - 2, "All three constant traces are inside the sampled plot");
                            verify([-2, -1, 0, 1, 2].some(dy => ink(pixel(included, x, y + dy), layer.colourOf(row), chart.colors.chartBackground)),
                                "Stacked preserves the measured " + count + "-count row in the shared gap pixel");
                        }
                    }
                    // Resolve the same authored gap at more than one pixel to
                    // distinguish a real segment break from joining equal values.
                    zoomTo([shown(14.11), shown(14.14)].sort((a, b) => a - b), paddedY);
                    observeRange();
                    const gap = logicalImage(chart);
                    const column = Math.floor((gapX - layer.xMin) / (layer.xMax - layer.xMin) * layer.width);
                    const background = pixel(gap, column, Math.floor(layer.height * .1));
                    for (let y = Math.floor(layer.height * .12); y < layer.height * .88; ++y)
                        compare(String(pixel(gap, column, y)), String(background),
                            "No line or Map interpolation joins across the resolved exclusion");
                    verifyRestored();
                    return;
                }
            }
            // Capture the chart and map the plot origin explicitly: a Qt item grab
            // uses the requested size but can retain the window's pixel origin.
            const blank = pixel(included, x, Math.floor(layer.height * .1));
            let offInk = false;
            for (let y = Math.floor(layer.height * .12); y < layer.height * .88; ++y) {
                offInk = offInk || String(pixel(full, x, y)) !== String(blank);
                compare(String(pixel(included, x, y)), String(blank), "Included-only leaves no Stacked segment, reduced-bin stroke or Map interpolation across an excluded interval; y=" + y + " x=" + x + " read=" + pixel(included, x, y) + " expected=" + blank + " referenceY=" + Math.floor(layer.height * .1));
            }
            verify(offInk, "Full-range control retains real measured ink at the same excluded x column");
            verifyRestored();
        }
    }
}
