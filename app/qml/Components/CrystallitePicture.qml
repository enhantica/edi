// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick3D

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The crystallite a shape size model describes (crysta ADR-0144), drawn as the structure view draws (ADR-0017 §16):
// its background, tone mapping, lights and material, an orthographic camera, and the cell's a, b and c directions
// from the body's centre as arrows in the structure view's axis colours, each lettered. The view is gated on 3-D as
// StructureView's is; without 3-D (the WebAssembly software backend) the three lengths are shown as text.
Rectangle {
    id: picture

    // The view model's crystalliteMesh, and the lengths text.
    property var mesh: ({})
    property string lengths: ""
    property FigureColors colors: FigureColors {}

    readonly property bool has3D: [GraphicsInfo.OpenGL, GraphicsInfo.Direct3D11, GraphicsInfo.Direct3D12, GraphicsInfo.Vulkan, GraphicsInfo.Metal].indexOf(GraphicsInfo.api) >= 0
    // StructureScene's: a dielectric of roughness 0.25 and specular amount 1, lit at the style table's intensities.
    readonly property real lightScale: 1.5 / Math.PI

    implicitWidth: EaStyle.Sizes.sideBarContentWidth
    implicitHeight: has3D ? EaStyle.Sizes.fontPixelSize * 12 : lengthsText.implicitHeight
    color: has3D ? colors.chartBackground : "transparent"
    border.color: has3D ? colors.appBorder : "transparent"
    border.width: EaStyle.Sizes.borderThickness

    // An axis arrow, lit as the body; `letter` names it at its tip.
    component Axis: Model {
        id: line

        property int axis: 0
        property color color
        readonly property alias tip: arrow.tip

        geometry: CrystalliteGeometry {
            id: arrow

            mesh: picture.mesh
            axis: line.axis
        }
        materials: PrincipledMaterial {
            baseColor: line.color
            metalness: 0
            roughness: 0.25
            specularAmount: 1
            cullMode: Material.NoCulling
        }
    }
    // An axis letter in its colour, in the app's font, bold, as the structure view's, just past the arrow's tip.
    component Letter: EaElements.Label {
        property Axis axis
        property View3D scene
        readonly property vector3d place: scene.camera && scene.width > 0 && scene.height > 0 ? scene.mapFrom3DScene(axis.mapPositionToScene(axis.tip.times(1.18))) : Qt.vector3d(0, 0, 0)

        x: place.x - width / 2
        y: place.y - height / 2
        color: axis.color
        font.bold: true
    }

    Loader {
        anchors.fill: parent
        anchors.margins: picture.border.width
        active: picture.has3D
        sourceComponent: View3D {
            id: view

            objectName: "sample_broadening.crystallite"
            camera: camera
            environment: SceneEnvironment {
                backgroundMode: SceneEnvironment.Color
                clearColor: picture.colors.chartBackground
                antialiasingMode: SceneEnvironment.MSAA
                antialiasingQuality: SceneEnvironment.High
                tonemapMode: SceneEnvironment.TonemapModeLinear
            }
            // The camera looks down -z; the crystallite is turned so c points up and a towards the viewer.
            OrthographicCamera {
                id: camera

                z: 4
                clipNear: 1
                clipFar: 8
                // The body's longest length is 1: it fills the shorter side with a margin.
                horizontalMagnification: Math.min(view.width, view.height) / 2.2
                verticalMagnification: horizontalMagnification

                DirectionalLight {
                    rotation: SceneLights.keyRotation
                    brightness: SceneLights.key * picture.lightScale
                    ambientColor: Qt.rgba(SceneLights.ambient * picture.lightScale, SceneLights.ambient * picture.lightScale, SceneLights.ambient * picture.lightScale, 1)
                }
                DirectionalLight {
                    rotation: SceneLights.fillRotation
                    brightness: SceneLights.fill * picture.lightScale
                }
            }
            Node {
                eulerRotation: Qt.vector3d(-70, 0, -30)

                Model {
                    geometry: CrystalliteGeometry {
                        mesh: picture.mesh
                    }
                    materials: PrincipledMaterial {
                        baseColor: EaStyle.Colors.themeAccent
                        metalness: 0
                        roughness: 0.25
                        specularAmount: 1
                        opacity: 0.85
                    }
                }
                Axis {
                    id: axisA

                    axis: 0
                    color: picture.colors.axisA
                }
                Axis {
                    id: axisB

                    axis: 1
                    color: picture.colors.axisB
                }
                Axis {
                    id: axisC

                    axis: 2
                    color: picture.colors.axisC
                }
            }
            Letter {
                axis: axisA
                scene: view
                text: "a"
            }
            Letter {
                axis: axisB
                scene: view
                text: "b"
            }
            Letter {
                axis: axisC
                scene: view
                text: "c"
            }
        }
    }

    EaElements.Label {
        id: lengthsText

        visible: !picture.has3D
        text: picture.lengths
    }
}
