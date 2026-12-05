// SPDX-License-Identifier: BSD-3-Clause
#include "crystallite_geometry.hpp"

#include <QByteArray>
#include <QVector3D>
#include <algorithm>
#include <cmath>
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

void CrystalliteGeometry::setAxis(int axis) {
    if (axis == axis_) return;
    axis_ = axis;
    rebuild();
    emit axisChanged();
}

void CrystalliteGeometry::rebuild() {
    clear();
    setStride(static_cast<int>(6 * sizeof(float)));
    addAttribute(Attribute::PositionSemantic, 0, Attribute::F32Type);
    addAttribute(Attribute::NormalSemantic, static_cast<int>(3 * sizeof(float)), Attribute::F32Type);
    if (axis_ >= 0) {
        // A shaft and a cone head from the centre to past the body (its longest length is 1), in the structure view's
        // proportions; each vertex is a position and a normal.
        const QVariantList direct = mesh_.value(QStringLiteral("direct")).toList();
        std::vector<float> vertices;
        QVector3D tip;
        if (axis_ < 3 && direct.size() == 9) {
            const QVector3D d =
                QVector3D(direct[3 * axis_].toFloat(), direct[3 * axis_ + 1].toFloat(), direct[3 * axis_ + 2].toFloat())
                    .normalized();
            constexpr float length = 0.85F, shaft = 0.018F, head = 0.05F, head_length = 0.13F;
            tip = d * length;
            // Two directions across the axis.
            const QVector3D u = QVector3D::crossProduct(d, std::abs(d.z()) < 0.9F ? QVector3D(0, 0, 1) : QVector3D(1, 0, 0))
                                    .normalized();
            const QVector3D w = QVector3D::crossProduct(d, u);
            const auto add = [&vertices](const QVector3D& p, const QVector3D& n) {
                vertices.insert(vertices.end(), {p.x(), p.y(), p.z(), n.x(), n.y(), n.z()});
            };
            constexpr int sides = 16;
            const QVector3D base = d * (length - head_length);
            for (int i = 0; i < sides; ++i) {
                const float a0 = 6.2831853F * float(i) / sides, a1 = 6.2831853F * float(i + 1) / sides;
                const QVector3D r0 = u * std::cos(a0) + w * std::sin(a0), r1 = u * std::cos(a1) + w * std::sin(a1);
                // The shaft's side.
                add(r0 * shaft, r0), add(base + r0 * shaft, r0), add(base + r1 * shaft, r1);
                add(r0 * shaft, r0), add(base + r1 * shaft, r1), add(r1 * shaft, r1);
                // The head's side, its normals tilted by the cone's slope, and its base.
                const float slope = head / head_length;
                const QVector3D n0 = (r0 + d * slope).normalized(), n1 = (r1 + d * slope).normalized();
                add(base + r0 * head, n0), add(tip, (n0 + n1).normalized()), add(base + r1 * head, n1);
                add(base, -d), add(base + r1 * head, -d), add(base + r0 * head, -d);
            }
        }
        setPrimitiveType(PrimitiveType::Triangles);
        setVertexData(QByteArray(reinterpret_cast<const char*>(vertices.data()),
                                 static_cast<qsizetype>(vertices.size() * sizeof(float))));
        setBounds(QVector3D(-1.F, -1.F, -1.F), QVector3D(1.F, 1.F, 1.F));
        if (tip != tip_) {
            tip_ = tip;
            emit tipChanged();
        }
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
