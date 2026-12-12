import QtQuick
import QtQuick3D
import QtQuick3D.Helpers
import Probe

View3D {
    environment: SceneEnvironment {
        clearColor: "white"
        backgroundMode: SceneEnvironment.Color
    }
    PerspectiveCamera {
        z: 700
    }
    DirectionalLight {}
    PrincipledMaterial {
        id: solid
        baseColor: "white"
        metalness: 0
        roughness: 0.5
    }
    Model {
        visible: part === "spheres" || part === "all"
        instancing: Instances { shape: "sphere" }
        geometry: SphereGeometry { radius: 1; segments: 16; rings: 8 }
        materials: [solid]
    }
    Model {
        visible: part === "cylinders" || part === "all"
        instancing: Instances { shape: "cylinder" }
        geometry: CylinderGeometry { radius: 1; length: 1; rings: 1; segments: 12 }
        materials: [solid]
    }
    Model {
        visible: part === "cones" || part === "all"
        instancing: Instances { shape: "sphere" }
        geometry: ConeGeometry { topRadius: 0; bottomRadius: 1; length: 1; rings: 1; segments: 16 }
        materials: [solid]
    }
    Model {
        visible: part === "polyhedra" || part === "all"
        geometry: Mesh { shared: false }
        materials: [
            PrincipledMaterial {
                baseColor: "white"
                vertexColorsEnabled: true
                cullMode: Material.NoCulling
                alphaMode: PrincipledMaterial.Blend
                opacity: 0.5
                depthDrawMode: Material.NeverDepthDraw
                metalness: 0
            }
        ]
    }
    Model {
        visible: part === "shared" || part === "all"
        geometry: Mesh { shared: true }
        materials: [
            PrincipledMaterial {
                baseColor: "white"
                vertexColorsEnabled: true
                cullMode: Material.NoCulling
                metalness: 0
            }
        ]
    }
}
