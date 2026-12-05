// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick3D

import EasyApplication.Gui.Style as EaStyle
import EasyApplication.Gui.Elements as EaElements

import edi.app

// The crystallite a shape size model describes (crysta ADR-0144), as the structure view draws: the body with the
// cell's a, b, c directions as lines from its centre, the view gated on 3-D as StructureView's is. Without 3-D (the
// WebAssembly software backend) its three lengths are shown as text.
Item {
    id: picture

    // The view model's crystalliteMesh, and the lengths text.
    property var mesh: ({})
    property string lengths: ""

    readonly property bool has3D: [GraphicsInfo.OpenGL, GraphicsInfo.Direct3D11, GraphicsInfo.Direct3D12, GraphicsInfo.Vulkan, GraphicsInfo.Metal].indexOf(GraphicsInfo.api) >= 0

    implicitWidth: EaStyle.Sizes.sideBarContentWidth
    implicitHeight: has3D ? EaStyle.Sizes.fontPixelSize * 12 : lengthsText.implicitHeight

    Loader {
        anchors.fill: parent
        active: picture.has3D
        sourceComponent: View3D {
            objectName: "sample_broadening.crystallite"
            environment: SceneEnvironment {
                clearColor: EaStyle.Colors.contentBackground
                backgroundMode: SceneEnvironment.Color
                antialiasingMode: SceneEnvironment.MSAA
            }
            // The camera looks down -z; the crystallite is turned so c points up and a towards the viewer.
            PerspectiveCamera {
                z: 3.4
                clipNear: 0.05
                fieldOfView: 30
            }
            DirectionalLight {
                eulerRotation: Qt.vector3d(-30, -40, 0)
                ambientColor: Qt.rgba(0.35, 0.35, 0.35, 1)
            }
            Node {
                eulerRotation: Qt.vector3d(-70, 0, -30)
                Model {
                    geometry: CrystalliteGeometry {
                        mesh: picture.mesh
                    }
                    materials: PrincipledMaterial {
                        baseColor: EaStyle.Colors.themeAccent
                        roughness: 0.6
                        opacity: 0.85
                    }
                }
                Model {
                    geometry: CrystalliteGeometry {
                        mesh: picture.mesh
                        axes: true
                    }
                    materials: PrincipledMaterial {
                        lighting: PrincipledMaterial.NoLighting
                        baseColor: EaStyle.Colors.themeForeground
                    }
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
