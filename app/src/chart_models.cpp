// SPDX-License-Identifier: BSD-3-Clause
#include "chart_models.hpp"

#include <QEvent>
#include <QLatin1StringView>

namespace edi_app {

namespace {
// Qt Graphs queues the start of a chart's axes at every frame and change of size. A Loader and a Repeater take a chart
// out of its window before they destroy it, and it may still change its size then. Without a window the start only logs
// a critical message. A chart put into a window again gets a new frame, which queues it again.
bool starts_without_window(const QObject* watched, const QEvent* event) {
    if (event->type() != QEvent::MetaCall) return false;
    const auto* const item = qobject_cast<const QQuickItem*>(watched);
    return item != nullptr && item->window() == nullptr &&
           QLatin1StringView(item->metaObject()->className()) == QLatin1StringView("AxisRenderer");
}
}  // namespace

void ChartHoverGuard::setView(QQuickItem* view) {
    if (view_ == view) return;
    if (view_) {
        view_->removeEventFilter(this);
        for (QObject* child : view_->children()) child->removeEventFilter(this);
    }
    view_ = view;
    if (view_) {
        view_->setAcceptHoverEvents(false);
        view_->installEventFilter(this);
        for (QObject* child : view_->children())
            if (child != this) child->installEventFilter(this);
    }
    emit viewChanged();
}

bool ChartHoverGuard::eventFilter(QObject* watched, QEvent* event) {
    if (watched == view_ && (event->type() == QEvent::HoverEnter || event->type() == QEvent::HoverMove ||
                             event->type() == QEvent::HoverLeave)) {
        event->ignore();
        return true;
    }
    if (watched == view_ && event->type() == QEvent::ChildAdded) {
        QObject* const child = static_cast<QChildEvent*>(event)->child();
        if (child != this) child->installEventFilter(this);
    }
    if (starts_without_window(watched, event)) return true;
    return QObject::eventFilter(watched, event);
}

ChartLegendModel::ChartLegendModel(QObject* parent) : QAbstractListModel(parent) {}

void ListedLegendModel::setRows(const QStringList& labels, const QStringList& colors, int selected,
                                const QStringList& hidden) {
    QList<Entry> entries;
    for (qsizetype i = 0; i < labels.size(); ++i) {
        Entry entry;
        entry.label = labels.at(i);
        entry.color = QColor(i < colors.size() ? colors.at(i) : QString());
        entry.mark = QStringLiteral("line");
        entry.markWidth = 3.0;  // the sample's thickness, pixels
        entry.selected = i == selected;
        entry.key = entry.label;
        entry.hidden = hidden.contains(entry.key);
        entries.append(entry);
    }
    setEntries(entries);
}

void ChartLegendModel::setEntries(const QList<Entry>& entries) {
    if (entries == entries_) {
        return;
    }
    const bool count_changed = entries.size() != entries_.size();
    beginResetModel();  // a handful of rows, replaced when the series or the theme change
    entries_ = entries;
    endResetModel();
    if (count_changed) {
        emit countChanged();
    }
}

int ChartLegendModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(entries_.size());
}

QVariant ChartLegendModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= entries_.size()) {
        return {};
    }
    const Entry& entry = entries_.at(index.row());
    switch (role) {
        case LabelRole:
        case Qt::DisplayRole: return entry.label;
        case ColorRole: return entry.color;
        case MarkRole: return entry.mark;
        case BraggRole: return entry.bragg;
        case MarkWidthRole: return entry.markWidth;
        case LabelTextsRole: return entry.labelTexts;
        case LabelColorsRole: return entry.labelColors;
        case SelectedRole: return entry.selected;
        case KeyRole: return entry.key;
        case HiddenRole: return entry.hidden;
        case MagneticRole: return entry.magnetic;
        default: return {};
    }
}

QHash<int, QByteArray> ChartLegendModel::roleNames() const {
    return {{LabelRole, "label"},
            {ColorRole, "color"},
            {MarkRole, "mark"},
            {BraggRole, "bragg"},
            {MarkWidthRole, "markWidth"},
            {LabelTextsRole, "labelTexts"},
            {LabelColorsRole, "labelColors"},
            {SelectedRole, "selected"},
            {KeyRole, "key"},
            {HiddenRole, "hidden"},
            {MagneticRole, "magnetic"}};
}

ChartBandModel::ChartBandModel(QObject* parent) : QAbstractListModel(parent) {}

void ChartBandModel::setBands(const QList<Band>& bands) {
    if (bands == bands_) {
        return;
    }
    const bool count_changed = bands.size() != bands_.size();
    beginResetModel();  // a handful of rows, replaced when the regions or the view change
    bands_ = bands;
    endResetModel();
    if (count_changed) {
        emit countChanged();
    }
}

int ChartBandModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(bands_.size());
}

QVariant ChartBandModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= bands_.size()) {
        return {};
    }
    const Band& band = bands_.at(index.row());
    switch (role) {
        case XMinRole: return band.x_min;
        case XMaxRole: return band.x_max;
        default: return {};
    }
}

QHash<int, QByteArray> ChartBandModel::roleNames() const {
    return {{XMinRole, "xMin"}, {XMaxRole, "xMax"}};
}

}  // namespace edi_app
