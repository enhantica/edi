// SPDX-License-Identifier: BSD-3-Clause
#include "seen_values_model.hpp"

#include <QPointer>

#include <utility>

namespace edi_app {

SeenValuesModel::SeenValuesModel(const QStringList& roles, const QString& first, int length, QObject* parent)
    : RowTableModel(roles, parent), first_(static_cast<int>(roles.indexOf(first))), length_(length) {}

void SeenValuesModel::setContentShown(bool shown) {
    if (shown == content_shown_) return;
    content_shown_ = shown;
    const QPointer<SeenValuesModel> self(this);
    emit contentShownChanged();
    if (self && content_shown_) tell(true);
}

QVariant SeenValuesModel::data(const QModelIndex& index, int role) const {
    const int at = seenIndex(role - Qt::UserRole - 1);
    return index.isValid() && at >= 0 ? told_.value(keyAt(index.row())).value(at) : RowTableModel::data(index, role);
}

QVariant SeenValuesModel::roleValue(int row, int column) const {
    const int at = seenIndex(column);
    return at >= 0 ? current().value(keyAt(row)).value(at) : RowTableModel::roleValue(row, column);
}

const SeenValuesModel::Values& SeenValuesModel::current() const {
    if (std::exchange(due_, false)) values_ = seenValues();
    return values_;
}

void SeenValuesModel::tellSeenValues(bool at_once) {
    if (content_shown_ || at_once) tell(false);
}

void SeenValuesModel::tell(bool all) {
    const Values before = std::exchange(told_, current());
    const QPointer<SeenValuesModel> self(this);
    for (int row = 0; self && row < count(); ++row) {
        const QList<QVariant> was = before.value(keyAt(row));
        const QList<QVariant> now = told_.value(keyAt(row));
        QList<int> roles;
        for (int i = 0; i < length_; ++i)
            if (all || was.value(i) != now.value(i)) roles.append(Qt::UserRole + 1 + first_ + i);
        if (!roles.isEmpty()) emit dataChanged(index(row), index(row), roles);
    }
}

}  // namespace edi_app
