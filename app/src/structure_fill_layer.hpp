// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_STRUCTURE_FILL_LAYER_HPP
#define EDI_APP_STRUCTURE_FILL_LAYER_HPP

#include <QList>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QtGraphs/QAreaSeries>
#include <QtQml/qqmlregistration.h>

namespace edi_app {

// Draws the pattern's structure areas in one image below the curve outlines.
class StructureFillLayer : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QRectF range READ range WRITE setRange NOTIFY rangeChanged)

   public:
    explicit StructureFillLayer(QQuickItem* parent = nullptr);

    QRectF range() const { return range_; }
    void setRange(const QRectF& range);
    Q_INVOKABLE void addSeries(QAreaSeries* series);
    void paint(QPainter* painter) override;

   signals:
    void rangeChanged();

   private:
    QRectF range_;
    QList<QPointer<QAreaSeries>> series_;
};

}  // namespace edi_app

#endif  // EDI_APP_STRUCTURE_FILL_LAYER_HPP
