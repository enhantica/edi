// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_CRYSTALLITE_GEOMETRY_HPP
#define EDI_APP_CRYSTALLITE_GEOMETRY_HPP

#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DGeometry>

namespace edi_app {

// The crystallite picture of the Sample broadening block (crysta ADR-0144): the shape's body as triangles, or with
// `axes` the cell's a, b and c directions as three lines from its centre. `mesh` is the view model's
// crystalliteMesh: "vertices" (position and normal, six floats a vertex), "indices" (three a triangle) and "direct"
// (the a, b, c axes, nine numbers).
class CrystalliteGeometry : public QQuick3DGeometry {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantMap mesh READ mesh WRITE setMesh NOTIFY meshChanged)
    Q_PROPERTY(bool axes READ axes WRITE setAxes NOTIFY axesChanged)

   public:
    explicit CrystalliteGeometry(QQuick3DObject* parent = nullptr);

    QVariantMap mesh() const { return mesh_; }
    void setMesh(const QVariantMap& mesh);
    bool axes() const { return axes_; }
    void setAxes(bool axes);

   signals:
    void meshChanged();
    void axesChanged();

   private:
    void rebuild();
    QVariantMap mesh_;
    bool axes_ = false;
};

}  // namespace edi_app

#endif  // EDI_APP_CRYSTALLITE_GEOMETRY_HPP
