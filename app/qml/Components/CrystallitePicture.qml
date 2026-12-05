// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick3D

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The crystallite a shape size model describes (crysta ADR-0144), drawn as the structure view draws (ADR-0017 §16):
// its background, tone mapping, lights and material, an orthographic camera, and the cell's a, b and c directions
// from the body's centre in the structure view's axis colours. The view is gated on 3-D as StructureView's is;
// without 3-D (the WebAssembly software backend) the three lengths are shown as text.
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

    component Axis: Model {
        id: line

        property int axis: 0
        property color color

        geometry: CrystalliteGeometry {
            mesh: picture.mesh
            axis: line.axis
        }
        materials: PrincipledMaterial {
            lighting: PrincipledMaterial.NoLighting
            baseColor: line.color
        }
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
                    axis: 0
                    color: picture.colors.axisA
                }
                Axis {
                    axis: 1
                    color: picture.colors.axisB
                }
                Axis {
                    axis: 2
                    color: picture.colors.axisC
                }
            }
        }
    }

    EaElements.Label {
        id: lengthsText

        visible: !picture.has3D
        text: picture.lengths
    }
}
