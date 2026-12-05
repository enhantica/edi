// SPDX-License-Identifier: BSD-3-Clause
#include "crystallite_geometry.hpp"

#include <QByteArray>
#include <QVector3D>
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace edi_app {

CrystalliteGeometry::CrystalliteGeometry(QQuick3DObject* parent) : QQuick3DGeometry(parent) {}

void CrystalliteGeometry::setMesh(const QVariantMap& mesh) {
    if (mesh == mesh_) return;
    mesh_ = mesh;
    rebuild();
    emit meshChanged();
}

void CrystalliteGeometry::setAxes(bool axes) {
    if (axes == axes_) return;
    axes_ = axes;
    rebuild();
    emit axesChanged();
}

void CrystalliteGeometry::rebuild() {
    clear();
    setStride(static_cast<int>(6 * sizeof(float)));
    addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
    addAttribute(Attribute::NormalSemantic, static_cast<int>(3 * sizeof(float)), Attribute::F32Type);
    if (axes_) {
        // Each axis from the centre to 0.8 of the body's scale (its longest length is 1).
        const QVariantList direct = mesh_.value(QStringLiteral("direct")).toList();
        std::vector<float> lines;
        for (int axis = 0; axis < 3 && direct.size() == 9; ++axis) {
            QVector3D v(direct[3 * axis].toFloat(), direct[3 * axis + 1].toFloat(), direct[3 * axis + 2].toFloat());
            v = v.normalized() * 0.8F;
            lines.insert(lines.end(), {0.F, 0.F, 0.F, 0.F, 0.F, 1.F, v.x(), v.y(), v.z(), 0.F, 0.F, 1.F});
        }
        setPrimitiveType(PrimitiveType::Lines);
        setVertexData(QByteArray(reinterpret_cast<const char*>(lines.data()),
                                 static_cast<qsizetype>(lines.size() * sizeof(float))));
        setBounds(QVector3D(-1.F, -1.F, -1.F), QVector3D(1.F, 1.F, 1.F));
    } else {
        const QByteArray vertices = mesh_.value(QStringLiteral("vertices")).toByteArray();
        setPrimitiveType(PrimitiveType::Triangles);
        setVertexData(vertices);
        setIndexData(mesh_.value(QStringLiteral("indices")).toByteArray());
        addAttribute(Attribute::IndexSemantic, 0, Attribute::U32Type);
        // A box corner, the farthest point, lies within sqrt(3)/2 of the centre: the longest length is 1.
        setBounds(QVector3D(-0.87F, -0.87F, -0.87F), QVector3D(0.87F, 0.87F, 0.87F));
    }
    update();
}

}  // namespace edi_app
