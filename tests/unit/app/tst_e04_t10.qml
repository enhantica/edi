import "../../fixtures/projects/ExampleRoots.js" as ExampleRoots
import QtQuick
import QtQuick.Controls
import QtTest
import EasyApplication.Gui.Style as EaStyle
import edi.app
import EdiAcceptance 1.0
import "UiInteraction.js" as Ui
import "E04Review.js" as Review
import "AtomsSelector.js" as Atoms

//  I17-I20. Hand-run while app-test is owner-disabled.
// The structure counts are independent of the production view. The toolbar
// follows the application layout, with features before the camera controls.
TestCase {
    id: test
    name: "E04T10StructureView"
    when: windowShown
    property var appWindow
    property var view
    Component {
        id: application
        Main {}
    }
    function init() {
        Session.closeProject();
        appWindow = Ui.createTestWindow(application, 1440, 900);
        verify(appWindow !== null, " gate 5 requires the production app window");
        appWindow.requestActivate();
        tryCompare(appWindow, "active", true, 2000, " gate 5 real pointer input reaches the active production window");
    }
    function cleanup() {
        Session.closeProject();
        appWindow.destroy();
    }
    function open(path) {
        Session.openProject(Probe.repoUrl(path));
        verify(Session.hasProject, " gate 5 opens the independent committed dataset");
        Ui.click(test, Probe, appWindow, "appBar.tab.structure");
        tryVerify(() => Review.find(Ui.page(appWindow), "structure.view") !== null, 5000, " gate 5 Structure page hosts the real structure view");
        view = Review.find(Ui.page(appWindow), "structure.view");
        tryVerify(() => view.current, 10000, " I12 first worker publication presents current geometry");
    }
    function object(name) {
        const result = findChild(view, name);
        verify(result !== null, " P5 view exposes its declared object identity: " + name);
        return result;
    }
    function click(name) {
        const deadline = Ui.readinessDeadline(test, 2000, "Structure toolbar " + name);
        Ui.clickDrawn(test, appWindow, object("structure.toolbar." + name), Qt.LeftButton, deadline);
    }
    function test_committed_structure_counts_data() {
        // Counts are independently measured crysta API values in packet P0 table 1.
        return [
            {
                tag: "cosio",
                path: "pd-neut-cwl_cosio-d20_start-1",
                atoms: 39,
                bonds: 34
            },
            {
                tag: "lbco",
                path: "pd-neut-cwl_lbco-hrpt_start-2",
                atoms: 15,
                bonds: 6
            },
            {
                tag: "ncaf",
                path: "pd-neut-tof_ncaf-wish-2bank_start-3",
                atoms: 90,
                bonds: 109
            }
        ];
    }
    function test_committed_structure_counts(data) {
        open(ExampleRoots.fixed(data.path + "/project"));
        compare(view.atomCount, data.atoms, " I3 root count is independent crysta position count");
        compare(view.bondCount, data.bonds, " I7 root count is independent crysta bond count");
        compare(view.cellEdgeCount, 12, " I2 root count exposes twelve cell edges");
        verify(view.revision > 0, " I12 a visible first scene has a publication revision");
        ["spheres", "cylinders", "shared", "labels", "legend", "hover"].forEach(name => object("structure.view." + name));
        const plot = object("structure.view.plot");
        const point = plot.mapToItem(view, plot.width / 2, plot.height / 2);
        verify(waitForRendering(view, 2000), " I19 the actual Structure plot draws before pointer input");
        const controller = view.controller;
        const rotation = String(controller.cameraRotation);
        mouseDrag(view, point.x, point.y, 24, 12);
        verify(String(controller.cameraRotation) !== rotation, " I19 a left drag rotates the actual view");
        const zoom = controller.magnification;
        mouseWheel(view, point.x, point.y, 0, 120);
        verify(controller.magnification > zoom, " I19 wheel input zooms the actual view");
        const centre = controller.projectedCentre(0);
        mouseDrag(view, point.x, point.y, 24, 12, Qt.RightButton);
        const moved = controller.projectedCentre(0);
        verify(moved.x !== centre.x && moved.y !== centre.y, " I19 a right drag pans the actual view");
    }
    function test_toolbar_buttons_tooltips_order_placement_and_defaults() {
        open(ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project"));
        const toolbar = object("structure.toolbar");
        const buttons = [["atoms", "Atoms: All"], ["labels", "Labels"], ["bonds", "Bonds"],
                         ["cell", "Cell"], ["axes", "Axes"], ["projection", "Parallel (orthographic) view"],
                         ["a", "View along a"], ["b", "View along b"], ["c", "View along c"], ["reset", "Reset view"]];
        const deadline = Ui.readinessDeadline(test, 2000, "Structure toolbar layout");
        verify(waitForPolish(toolbar, deadline()), " I18 the Structure toolbar completes layout");
        appWindow.update();
        verify(waitForRendering(toolbar, deadline()), " I18 the Structure toolbar actually draws");
        let previous = Qt.point(-1, -1);
        for (const [name, tooltip] of buttons) {
            const button = object("structure.toolbar." + name);
            // The toolbar gives a new button its place in a later layout: wait until two readings agree.
            let place = "";
            tryVerify(() => {
                const at = button.mapToItem(view, 0, 0), now = [at.x, at.y, button.width, button.height].join(" "), stands = now === place;
                place = now;
                return stands && button.visible && Ui.exposed(button);
            }, 2000, " I18 available features have visible buttons: " + name);
            compare(button.toolTip, tooltip, " I18 the ordered Structure control has its published tooltip: " + name);
            if (name !== "atoms")
                compare(button.width, button.height, " I18 the icon buttons keep their square shape");
            const point = button.mapToItem(view, 0, 0);
            verify(point.y > 0 && point.y + button.height < view.height / 3 &&
                   (point.y > previous.y + 1 || (Math.abs(point.y - previous.y) <= 1 && point.x > previous.x)),
                   " I18 features precede the camera controls in the view's top band: " + name);
            previous = point;
        }
        const moments = findChild(view, "structure.toolbar.moments");
        verify(!moments || !moments.visible, " I18 no unused moments feature is offered");
        const atoms = object("structure.toolbar.atoms");
        Atoms.checkEntries(test, atoms, ["All", "Asymmetric unit (crystal)", "None"]);
        Atoms.checkSelected(test, atoms, "All");
        compare(view.options.atoms, "all", " I18 the default shows all atoms");
        ["bonds", "cell", "axes"].forEach(name => verify(object("structure.toolbar." + name).checked, " I18 default available geometry features are on"));
        verify(!object("structure.toolbar.labels").checked, " I18 labels start off");
        const colors = object("structure.toolbar.colors");
        compare(colors.currentText, "Jmol", " I18 colour scheme defaults to the base's Jmol palette");
        compare(colors.count, 2, " I18 colour selector offers exactly the two published schemes");
        compare(colors.textAt(0), "Jmol", " I18 Jmol is the first colour scheme");
        compare(colors.textAt(1), "VESTA", " I18 VESTA is the second colour scheme");
        const save = Ui.control(Probe, appWindow, "mainArea.saveImage");
        const button = Ui.control(Probe, appWindow, "mainArea.saveImage.button");
        verify(save && button && Ui.exposed(button), " I18 the actual Structure view offers its Save image action");
        compare(button.toolTip, "Save image", " I18 the shared image action names its purpose");
        compare(save.target, view.imageItem, " I18 Save image targets the currently drawn structure");
        const at = button.mapToItem(view, 0, 0);
        verify(at.x >= 0 && at.x < view.width / 2 && at.y > view.height / 2,
               " I18 the shared Save image action sits in the view's bottom-left corner");
    }

    function test_opened_popup_shows_its_entries_data() {
        return [
            {
                tag: "colors-light",
                control: "structure.toolbar.colors",
                dark: false,
                entries: ["Jmol", "VESTA"]
            },
            {
                tag: "colors-dark",
                control: "structure.toolbar.colors",
                dark: true,
                entries: ["Jmol", "VESTA"]
            },
            {
                tag: "atom-view-light",
                control: "structure.toolbar.atomView",
                dark: false,
                entries: ["Covalent radius", "Van der Waals radius", "Ionic radius", "Displacement"]
            },
            {
                tag: "atom-view-dark",
                control: "structure.toolbar.atomView",
                dark: true,
                entries: ["Covalent radius", "Van der Waals radius", "Ionic radius", "Displacement"]
            }
        ];
    }
    function test_opened_popup_shows_its_entries(data) {
        // I18 and D11's externally declared choices must be drawn, not only counted.
        EaStyle.Colors.theme = data.dark ? EaStyle.Colors.DarkTheme : EaStyle.Colors.LightTheme;
        open(ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project"));
        const combo = object(data.control);
        verify(combo !== null, " I18/D11 real selected page owns the popup control");
        Ui.scrollIntoView(combo);
        tryVerify(() => Ui.exposed(combo), 2000, " I18/D11 popup is opened by an exposed user control");
        verify(waitForPolish(appWindow, 2000), " gate 5 popup opener has completed its real layout");
        tryVerify(() => !Ui.moving(appWindow.contentItem), 2000, " gate 5 popup opener's page has finished moving");
        mouseClick(combo, combo.width / 2, combo.height / 2);
        tryCompare(combo.popup, "opened", true, 2000, " I18/D11 mouse input really opened the popup");
        const list = combo.popup.contentItem;
        compare(list.count, data.entries.length, " I18/D11 opened popup has every independently named entry");
        data.entries.forEach((expected, index) => {
            tryVerify(() => list.itemAtIndex(index) !== null, 2000, " I18/D11 every popup entry is materialised");
            const entry = list.itemAtIndex(index);
            compare(entry.text, expected, " I18/D11 the opened entry actually carries its required visible text");
            const label = entry.contentItem;
            compare(label.text, expected, " I18/D11 the actual drawn popup label names its independently declared choice");
            let effectiveOpacity = label.color.a;
            for (let ancestor = label; ancestor; ancestor = ancestor.parent) {
                verify(ancestor.visible && ancestor.opacity > 0, " gate 5 opened popup text has no invisible or transparent visual ancestor");
                effectiveOpacity *= ancestor.opacity;
            }
            const contrast = Math.abs(label.color.r - combo.popup.background.color.r) + Math.abs(label.color.g - combo.popup.background.color.g) + Math.abs(label.color.b - combo.popup.background.color.b);
            verify(contrast * effectiveOpacity > .1, " gate 5 popup glyph colour remains visibly distinct after actual inherited opacity");
            verify(Ui.rendered(label) && label.opacity > 0 && label.color.a > 0 && label.contentWidth > 0 && label.contentHeight > 0, " I18/D11 popup text has visible unclipped nonempty glyph geometry");
            verify(waitForRendering(entry), " gate 5 popup label reaches a rendered frame");
            const image = grabImage(entry);
            // Text ink must change an interior pixel from the label's blank margin.
            // No screenshot golden or product-generated correctness value is used.
            const blank = image.pixel(image.width - 2, Math.floor(image.height / 2));
            let ink = false;
            for (let y = 2; y < image.height - 2 && !ink; ++y)
                for (let x = 2; x < image.width - 2 && !ink; ++x) {
                    const pixel = image.pixel(x, y);
                    ink = Math.abs(pixel.r - blank.r) + Math.abs(pixel.g - blank.g) + Math.abs(pixel.b - blank.b) > .1;
                }
            verify(ink, " gate 5 each opened popup entry draws visible text ink in both themes");
        });
        const choice = list.itemAtIndex(data.entries.length - 1);
        mouseClick(choice, choice.width / 2, choice.height / 2);
        tryCompare(combo, "currentIndex", data.entries.length - 1, 2000, " I18/D11 visible last entry accepts real pointer input");
        tryCompare(combo.popup, "opened", false, 2000, " I18/D11 selecting a visible entry closes the popup");
    }
    function test_nuclear_atom_choices() {
        open(ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project"));
        tryVerify(() => Ui.control(Probe, appWindow, "structure.toolbar.atoms") !== null, 5000,
                  "The nuclear Atoms selector is exposed after the toolbar settles");
        const atoms = object("structure.toolbar.atoms");
        Atoms.checkEntries(test, atoms, ["All", "Asymmetric unit (crystal)", "None"]);
        // Perovskite: one Co in the centre and the six face centres of O. La and Ba share the corners, so they are
        // drawn as shared atoms, not as spheres. The asymmetric unit has one Co and one O.
        const all = 7;
        tryCompare(view.controller.spheres, "count", all, 5000, "All draws the centre and the six faces of the cubic cell");
        Atoms.select(test, Probe, appWindow, atoms, "Asymmetric unit (crystal)");
        tryCompare(view.controller.spheres, "count", 2, 2000, "The nuclear asymmetric-unit choice draws one Co and one O");
        Atoms.select(test, Probe, appWindow, atoms, "None");
        tryCompare(view.controller.spheres, "count", 0, 2000, "None removes all nuclear atoms");
        Atoms.select(test, Probe, appWindow, atoms, "All");
        tryCompare(view.controller.spheres, "count", all, 2000, "All restores the nuclear spheres");
    }
    function test_projection_reset_and_feature_behaviour() {
        open(ExampleRoots.fixed("pd-neut-cwl_lbco-hrpt_start-2/project"));
        const projection = object("structure.toolbar.projection");
        click("projection");
        tryCompare(view.controller, "projection", "perspective", 2000, " I18 one click selects the real perspective camera");
        compare(projection.toolTip, "Perspective view", " I18 the tooltip describes the actual perspective camera");
        ["a", "b", "c"].forEach(name => click(name));
        click("reset");
        compare(projection.toolTip, "Perspective view", " I18 reset preserves the selected projection");
        click("projection");
        tryCompare(view.controller, "projection", "orthographic", 2000, " I18 a second click selects the real orthographic camera");
        compare(projection.toolTip, "Parallel (orthographic) view", " I18 the tooltip describes the actual orthographic camera");
        ["labels", "bonds", "cell", "axes"].forEach(name => {
            const button = object("structure.toolbar." + name);
            const before = button.checked;
            click(name);
            compare(button.checked, !before, " I18 each feature button changes actual view options");
            click(name);
            compare(button.checked, before, " I18 a second feature toggle restores its prior state");
        });
        click("cell");
        compare(view.cellEdgeCount, 0, " I8 cell toggle removes the actual cell edges");
        click("cell");
        compare(view.cellEdgeCount, 12, " I8 cell toggle restores the actual cell edges");
        click("bonds");
        compare(view.bondCount, 0, " I7 bond toggle removes the actual bond cylinders");
        click("bonds");
        compare(view.bondCount, 6, " I7 bond toggle restores the independently counted bonds");
    }
}
