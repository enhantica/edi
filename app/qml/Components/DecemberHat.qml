// SPDX-License-Identifier: BSD-3-Clause
pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes

import "DecemberIntro.js" as Seasonal

Item {
    id: hatAnchor

    required property real diameter
    required property var pose

    readonly property var motion: Seasonal.decemberIntro
    readonly property real unit: diameter / motion.hatDiameter

    Shape {
        id: cloth

        preferredRendererType: Shape.CurveRenderer
        antialiasing: true
        x: hatAnchor.pose.x * hatAnchor.unit
        y: hatAnchor.pose.y * hatAnchor.unit
        transformOrigin: Item.TopLeft
        scale: hatAnchor.unit
        rotation: hatAnchor.pose.tilt

        ShapePath {
            strokeColor: "transparent"
            fillGradient: LinearGradient {
                y1: 6
                y2: 10.4
                GradientStop {
                    position: 0
                    color: "#45083b62"
                }
                GradientStop {
                    position: 1
                    color: "#00083b62"
                }
            }
            PathSvg {
                path: hatAnchor.motion.contactShadow
            }
        }
        ShapePath {
            strokeColor: "#a61d39"
            strokeWidth: 0.65
            joinStyle: ShapePath.RoundJoin
            fillGradient: LinearGradient {
                y1: -24
                x2: 8
                y2: 1
                GradientStop {
                    position: 0
                    color: "#ff6a76"
                }
                GradientStop {
                    position: 0.46
                    color: "#df283e"
                }
                GradientStop {
                    position: 1
                    color: "#a61d39"
                }
            }
            PathSvg {
                path: hatAnchor.pose.cap
            }
        }
        ShapePath {
            fillColor: "#80a61d39"
            strokeColor: "transparent"
            PathSvg {
                path: hatAnchor.pose.fold
            }
        }
        ShapePath {
            fillColor: "transparent"
            strokeColor: "#61fff1db"
            strokeWidth: 0.75
            capStyle: ShapePath.RoundCap
            PathSvg {
                path: hatAnchor.pose.glint
            }
        }
        ShapePath {
            strokeColor: "#d4cbd2"
            strokeWidth: 0.45
            fillGradient: LinearGradient {
                y1: -6
                x2: 2
                y2: 7
                GradientStop {
                    position: 0
                    color: "#ffffff"
                }
                GradientStop {
                    position: 0.54
                    color: "#fffaf4"
                }
                GradientStop {
                    position: 1
                    color: "#ddd4dc"
                }
            }
            PathSvg {
                path: hatAnchor.pose.cuff
            }
        }
        ShapePath {
            fillColor: "transparent"
            strokeColor: "#bfffffff"
            strokeWidth: 0.7
            capStyle: ShapePath.RoundCap
            PathSvg {
                path: hatAnchor.pose.cuffLight
            }
        }
        Shape {
            preferredRendererType: Shape.CurveRenderer
            antialiasing: true
            x: hatAnchor.pose.pomX
            y: hatAnchor.pose.pomY

            ShapePath {
                strokeColor: "#d5cbd2"
                strokeWidth: 0.45
                fillGradient: RadialGradient {
                    centerX: -2
                    centerY: -3
                    centerRadius: 9
                    focalX: -2
                    focalY: -3
                    GradientStop {
                        position: 0
                        color: "#ffffff"
                    }
                    GradientStop {
                        position: 0.59
                        color: "#fffaf5"
                    }
                    GradientStop {
                        position: 1
                        color: "#d7ccd7"
                    }
                }
                PathSvg {
                    path: hatAnchor.motion.pom
                }
            }
        }
    }
}
