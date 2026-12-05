// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_CRYSTALLITE_GEOMETRY_HPP
#define EDI_APP_CRYSTALLITE_GEOMETRY_HPP

#include <QVariantMap>
#include <QtQml/qqmlregistration.h>
#include <QtQuick3D/QQuick3DGeometry>

namespace edi_app {

// The crystallite picture of the Sample broadening block (crysta ADR-0144): the shape's body as triangles, or with
// `axis` 0, 1 or 2 the cell's a, b or c direction as a line from its centre, so each takes its own colour. `mesh` is the view model's
// crystalliteMesh: "vertices" (position and normal, six floats a vertex), "indices" (three a triangle) and "direct"
// (the a, b, c axes, nine numbers).
class CrystalliteGeometry : public QQuick3DGeometry {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QVariantMap mesh READ mesh WRITE setMesh NOTIFY meshChanged)
    Q_PROPERTY(int axis READ axis WRITE setAxis NOTIFY axisChanged)

   public:
    explicit CrystalliteGeometry(QQuick3DObject* parent = nullptr);

    QVariantMap mesh() const { return mesh_; }
    void setMesh(const QVariantMap& mesh);
    int axis() const { return axis_; }
    void setAxis(int axis);

   signals:
    void meshChanged();
    void axisChanged();

   private:
    void rebuild();
    QVariantMap mesh_;
    int axis_ = -1;  // the body
};

}  // namespace edi_app

#endif  // EDI_APP_CRYSTALLITE_GEOMETRY_HPP
