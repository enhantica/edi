// SPDX-License-Identifier: BSD-3-Clause
#include "structure_fill_layer.hpp"

#include <QPainter>
#include <QPolygonF>
#include <QtGraphs/QXYSeries>
#include <algorithm>
#include <cmath>
#include <iterator>

namespace edi_app {

StructureFillLayer::StructureFillLayer(QQuickItem* parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
}

void StructureFillLayer::setRange(const QRectF& range) {
    if (range == range_) return;
    range_ = range;
    emit rangeChanged();
    update();
}

void StructureFillLayer::addSeries(QAreaSeries* series) {
    if (series == nullptr || series_.contains(series)) return;
    // The last structure added is painted first, as when each area was inserted at index zero.
    series_.prepend(series);
    connect(series, &QAreaSeries::update, this, [this] { update(); });
    connect(series, &QObject::destroyed, this, [this] {
        series_.removeIf([](const QPointer<QAreaSeries>& entry) { return entry.isNull(); });
        update();
    });
    update();
}

void StructureFillLayer::paint(QPainter* painter) {
    if (range_.isEmpty()) return;

    // The painted item's image target rasterizes these polygons on the CPU. The
    // scene graph composites the finished image on each graphics backend.
    painter->setPen(Qt::NoPen);
    const auto to_plot = [this](const QPointF& point) {
        return QPointF((point.x() - range_.left()) / range_.width() * width(),
                       (range_.bottom() - point.y()) / range_.height() * height());
    };
    const auto finite = [](const QPointF& point) { return std::isfinite(point.x()) && std::isfinite(point.y()); };
    for (const auto& series : series_) {
        if (!series || !series->isVisible() || series->color().alpha() == 0) continue;
        const auto* upper = series->upperSeries();
        const auto* lower = series->lowerSeries();
        if (!upper || !lower || upper->count() < 2 || upper->count() != lower->count()) continue;

        const auto bottom = lower->points();
        QPolygonF polygon(upper->points());
        polygon.reserve(polygon.size() + bottom.size());
        std::copy(bottom.rbegin(), bottom.rend(), std::back_inserter(polygon));
        std::transform(polygon.begin(), polygon.end(), polygon.begin(), to_plot);
        if (!std::all_of(polygon.cbegin(), polygon.cend(), finite)) continue;
        painter->setBrush(series->color());
        painter->drawPolygon(polygon);
    }
}

}  // namespace edi_app
