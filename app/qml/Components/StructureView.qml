// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick3D

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The structure view (edi ADR-0017 §16, ADR-0022): the core's structure scene on Qt Quick 3D,
// diffraction-lib's view in easydiffractionbeta's toolbar style. The atoms and the bonds are instanced from
// C++ (one table per mesh, filled by the controller), with no QML object per atom, bond, edge or label. The
// colour scheme and the toolbar share one line centred at the view's top, and the element legend sits at its
// bottom left (owner, 2026-10-11). The 3D item exists only where Qt Quick draws through a 3D API; elsewhere the
// view shows a line of text, with the same state.
Rectangle {
    id: view

    // One accessible part in the browser, where Qt reads a flat page again for each of its items.
    Accessible.role: Accessible.Grouping
    Accessible.ignored: Qt.platform.os !== "wasm"

    // What the main view's Save image takes when this is the shown tab: the item, its toolbar (hidden while the image
    // is taken), the file name, and whether the toolbar's band is cut off.
    readonly property Item imageItem: view
    readonly property Item imageToolbar: toolbarRow
    readonly property string imageName: "structure"
    readonly property bool imageCropsToolbar: false

    property StructureViewModel structure: null
    property StructureViewOptions options: null
    // The legend's width when it was last shown: the band the drawing keeps clear for it.
    property real legendWidth: 0
    function keepLegendWidth() {
        if (legend.visible && legend.width > 0)
            legendWidth = legend.width;
    }
    // The report's input (edi ADR-0036): set, the view draws the report model's scene of `reportStructure` with no
    // toolbar. A drag still turns it, and the wheel scrolls what holds it.
    property ReportViewModel report: null
    // The theme colours the view draws with; a PDF's figure takes the light ones.
    property FigureColors colors: FigureColors {}
    property string reportStructure: ""
    // Set on the Report page's preview figure: the toolbar's camera buttons; the PDF's copies draw no toolbar.
    property bool reportToolbar: false

    // The moment arrows' colours follow the app's preference (edi ADR-0078).
    Binding {
        target: view.options
        property: "momentColours"
        value: Preferences.momentColours
        when: view.options !== null
    }
    // The view is on the page and the tab the window shows: its page binds it, as the pattern chart's (a loaded
    // page that is not shown stays visible, clipped out of the window). A view not shown prepares nothing and
    // presents once, with the latest source, when it is shown again; a view no page hides is shown.
    property bool shown: true

    // The controller's state, by name, for the tests and the toolbar.
    readonly property StructureViewController controller: controller
    readonly property bool current: controller.current
    readonly property int revision: controller.revision
    readonly property int atomCount: controller.atomCount
    readonly property int bondCount: controller.bondCount
    readonly property int cellEdgeCount: controller.cellEdgeCount
    readonly property string detail: controller.detail
    readonly property string projection: controller.projection
    // Where Qt Quick draws through a graphics API Qt Quick 3D supports (software OpenGL included). While the
    // API is unknown, before the view is in a window, neither the 3D item nor the text exists.
    readonly property bool apiKnown: GraphicsInfo.api !== GraphicsInfo.Unknown
    readonly property bool has3D: [GraphicsInfo.OpenGL, GraphicsInfo.Direct3D11, GraphicsInfo.Direct3D12, GraphicsInfo.Vulkan, GraphicsInfo.Metal].indexOf(GraphicsInfo.api) >= 0
    // The report's structure view has the chart figures' padding (the owner, 2026-11-24).
    readonly property real margin: view.report ? AppSizes.mainAreaMargin : EaStyle.Sizes.fontPixelSize
    // The main area's margin, left of the legend and right of the toolbar (owner, 2026-10-05).
    readonly property real sideMargin: AppSizes.mainAreaMargin
    // How far the toolbar's right edge is from the view's: the block selector row above ends there too.
    readonly property real toolbarRightInset: sideMargin
    readonly property View3D view3d: scene.item as View3D

    objectName: "structure.view"
    // EasyApp's chart background, as easydiffractionbeta's structure view (the owner, 2026-10-02), opaque behind
    // the 3D item, which clears to it too.
    color: view.transparentImage ? "transparent" : view.colors.chartBackground
    clip: true
    // Save image's background (SaveImageButton): none while a transparent image is taken.
    property bool transparentImage: false

    StructureViewController {
        id: controller

        // First, so a view made where it is not shown prepares nothing until it is.
        active: view.shown && view.visible
        structure: view.structure
        options: view.options
        report: view.report
        reportStructure: view.reportStructure
        dark: view.colors.isDarkPalette
        // Every style colour from EasyApp's EaStyle.Colors, as easydiffractionbeta's structure view uses them (the
        // owner, 2026-10-02): the cell edges grey, the axes red, green and blue, the labels in the foreground
        // colour over a halo of the background. Lighting and atom colours are diffraction-lib's.
        edgeColor: view.colors.isDarkPalette ? view.colors.themeForeground : view.colors.grey
        // a, b and c in red, green and blue, as crystallography draws them (the owner, 2026-11-16), lighter on dark.
        axisColorA: view.colors.isDarkPalette ? "#ef5350" : "#d32f2f"
        axisColorB: view.colors.isDarkPalette ? "#66bb6a" : "#2e7d32"
        axisColorC: view.colors.isDarkPalette ? "#42a5f5" : "#1565c0"
        labelColor: view.colors.themeForeground
        haloColor: view.colors.chartBackground
        viewportWidth: view.width
        viewportHeight: view.height
        // The band kept clear at the top for the toolbar: its height with its margins.
        topBand: view.report && !view.reportToolbar ? 0 : toolbarRow.height + 2 * view.margin
        // And at either side for the legend: its width with its margin, and a gap before the drawing. Kept while the
        // atoms are hidden, which hides the legend, so a show or hide keeps the camera (the owner, 2026-11-03).
        sideBand: view.legendWidth > 0 && controller.hasSites ? view.sideMargin + view.legendWidth + view.margin : 0
        spheres: structureScene.spheres
        cylinders: structureScene.cylinders
        triadShafts: structureScene.triadShafts
        triadHeads: structureScene.triadHeads
        shared: structureScene.shared
        polyhedra: structureScene.polyhedra
        labels: labelLayer
    }

    // A view shown while its page is still sliding in gets no new frame once the page stops (a project opened on
    // Analysis showed only the axis letters until a resize): it asks for frames until it stays in place.
    Timer {
        id: frameRequest

        property point last: Qt.point(NaN, NaN)
        property int left: 0

        interval: 50
        repeat: true
        onTriggered: {
            if (!view.view3d) {
                stop();
                return;
            }
            view.view3d.update();
            const at = view.view3d.mapToItem(null, 0, 0);
            if ((at.x === last.x && at.y === last.y) || --left <= 0)
                stop();
            last = at;
        }
    }
    function requestFrames() {
        frameRequest.last = Qt.point(NaN, NaN);
        frameRequest.left = 40;
        frameRequest.restart();
    }
    Connections {
        target: controller
        function onRevisionChanged() {
            view.requestFrames();
        }
        function onActiveChanged() {
            if (controller.active)
                view.requestFrames();
        }
    }

    // The scene, on every platform; the View3D below draws it where there is a 3D API.
    StructureScene {
        id: structureScene

        controller: controller
    }

    // The scene, its labels and the legend.
    Item {
        id: capture

        anchors.fill: parent

        Rectangle {
            anchors.fill: parent
            color: view.color
        }
        Loader {
            id: scene

            anchors.fill: parent
            active: view.has3D
            sourceComponent: View3D {
                importScene: structureScene
                camera: structureScene.camera
                environment: SceneEnvironment {
                    backgroundMode: view.transparentImage ? SceneEnvironment.Transparent : SceneEnvironment.Color
                    clearColor: view.colors.chartBackground
                    antialiasingMode: SceneEnvironment.MSAA
                    antialiasingQuality: SceneEnvironment.High
                    // Linear light out to sRGB, as three.js renders diffraction-lib's view.
                    tonemapMode: SceneEnvironment.TonemapModeLinear
                }
            }
        }
        StructureLabelLayer {
            id: labelLayer

            objectName: "structure.view.labels"
            anchors.fill: parent
            font.family: EaStyle.Fonts.fontFamily
            font.pixelSize: EaStyle.Sizes.fontPixelSize
            font.weight: Font.Bold
            // The app's font and size, as every chart's labels (the owner, 2026-10-26); only bold, for the axis letters.
            letterFont.family: EaStyle.Fonts.fontFamily
            letterFont.bold: true
            letterFont.pixelSize: EaStyle.Sizes.fontPixelSize
        }
        ChartLegend {
            id: legend
            objectName: "structure.view.legend"
            colors: view.colors
            minimumHeight: AppSizes.toolbarControlSize
            rowHeight: AppSizes.structureLegendRowHeight
            // Bottom right: the bottom-left corner holds Save image (the owner, 2026-11-16).
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: view.margin
            anchors.rightMargin: view.sideMargin
            entries: controller.legend
            labelInColor: false
            visible: controller.legend.count > 0
            onWidthChanged: view.keepLegendWidth()
            onVisibleChanged: view.keepLegendWidth()
        }
        EaElements.Label {
            objectName: "structure.view.unavailable"
            anchors.centerIn: parent
            visible: view.apiKnown && !view.has3D
            color: view.colors.themeForegroundMinor
            text: qsTr("The structure view needs a 3D graphics API, which this display does not provide")
        }
    }

    // Drag rotates, the wheel zooms about the pointer, a right drag pans; hovering names the atom under the
    // pointer by the surface Qt's pick hits (edi ADR-0022 §7).
    MouseArea {
        id: pointer

        property point last

        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        hoverEnabled: true
        preventStealing: view.report !== null
        onPressed: mouse => ApplicationInfo.structurePointer(mouse, 0)
        onPositionChanged: mouse => ApplicationInfo.structurePointer(mouse, 1)
        onExited: hover.text = ""
        onWheel: wheel => ApplicationInfo.structurePointer(wheel, 2)
    }

    // The colour scheme and the toolbar, a toolbar group's spacing apart, in one line centred under the block
    // selector row (owner, 2026-10-11).
    // The controls row every chart has (ToolbarLines): the colour scheme, then the structure toolbar's controls.
    ToolbarLines {
        id: toolbarRow

        objectName: "structure.toolbar"
        x: 0
        y: view.margin
        width: view.width
        height: implicitHeight
        visible: !view.report || view.reportToolbar
        leftEdge: view.sideMargin
        rightEdge: view.width - view.toolbarRightInset

        ToolbarComboBox {
            objectName: "structure.toolbar.colors"
            visible: !view.report
            toolTip: qsTr("Colour scheme (adjusted for contrast in labels and tables)")
            // The schemes' names as their authors spell them; the options keep diffraction-lib's tokens.
            model: ["Jmol", "VESTA"]
            shownIndex: view.options && view.options.colorScheme === "vesta" ? 1 : 0
            onActivated: index => ApplicationInfo.structureColourChoice(index)
        }
        StructureToolbar {
            id: toolbar

            controller: controller
            options: view.options
            features: !view.report
        }
    }

    // The structure's own area under the controls row: what a tutorial callout about the view points at.
    Item {
        objectName: "structure.view.plot"
        y: toolbarRow.visible ? toolbarRow.y + toolbarRow.height : 0
        width: view.width
        height: view.height - y
    }
    // Whether the structure is drawn under `rect` (window coordinates): the box round its atoms' centres, as the camera
    // projects them, an atom's size wider. A tutorial callout over the view sits outside it.
    function tutorialPlotted(rect: rect): bool {
        let left = Infinity, top = Infinity, right = -Infinity, bottom = -Infinity;
        for (let i = 0; i < controller.atomCount; ++i) {
            const centre = controller.projectedCentre(i);
            if (!isFinite(centre.x) || !isFinite(centre.y))
                continue;
            const at = view.mapToItem(null, centre.x, centre.y);
            left = Math.min(left, at.x);
            right = Math.max(right, at.x);
            top = Math.min(top, at.y);
            bottom = Math.max(bottom, at.y);
        }
        const reach = view.margin * 3;
        return left <= right && rect.x < right + reach && left - reach < rect.x + rect.width && rect.y < bottom + reach && top - reach < rect.y + rect.height;
    }

    // The atom under the pointer: its label, its parts and its coordinates, beside the pointer.
    Rectangle {
        id: hover

        property alias text: hoverLabel.text

        function show(x, y) {
            ApplicationInfo.structureHoverShow(x, y);
        }

        objectName: "structure.view.hover"
        visible: text !== ""
        width: hoverLabel.width
        height: hoverLabel.height
        color: view.colors.mainContentBackgroundHalfTransparent
        border.color: view.colors.chartGridLine
        border.width: EaStyle.Sizes.borderThickness

        EaElements.Label {
            id: hoverLabel

            padding: view.margin * 0.5
        }
    }
}
