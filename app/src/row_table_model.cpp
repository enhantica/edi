// SPDX-License-Identifier: BSD-3-Clause
#include "row_table_model.hpp"

#include <QHash>
#include <QPointer>
#include <QSet>

#include <algorithm>
#include <utility>

namespace edi_app {

RowTableModel::RowTableModel(const QStringList& roles, QObject* parent) : QAbstractListModel(parent), roles_(roles) {
    for (int i = 0; i < roles_.size(); ++i) role_names_.insert(Qt::UserRole + 1 + i, roles_.at(i).toUtf8());
}

int RowTableModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : count(); }

QVariant RowTableModel::data(const QModelIndex& index, int role) const {
    const int column = roleIndex(role);
    if (!index.isValid() || index.row() >= rows_.size() || column < 0 || column >= roles_.size()) {
        return {};
    }
    return roleValue(index.row(), column);
}

QHash<int, QByteArray> RowTableModel::roleNames() const { return role_names_; }

bool RowTableModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    const int column = roleIndex(role);
    return index.isValid() && column >= 0 && column < roles_.size() && setRole(index.row(), roles_.at(column), value);
}

Qt::ItemFlags RowTableModel::flags(const QModelIndex& index) const {
    return QAbstractListModel::flags(index) | Qt::ItemIsEditable;
}

bool RowTableModel::setRole(int, const QString&, const QVariant&) { return false; }

QVariant RowTableModel::get(int row, const QString& role) const {
    const int column = static_cast<int>(roles_.indexOf(role));
    if (row < 0 || row >= rows_.size() || column < 0) {
        return {};
    }
    return roleValue(row, column);
}

void RowTableModel::setTableRows(const QList<Row>& target) {
    const QPointer<RowTableModel> self(this);
    const qsizetype before = rows_.size();
    const auto find = [](const QList<Row>& rows, const void* key, qsizetype from) {
        for (qsizetype i = from; i < rows.size(); ++i) {
            if (rows.at(i).key == key) {
                return i;
            }
        }
        return qsizetype(-1);
    };
    // The rows no longer wanted, found through a set of the wanted keys: one pass, whatever the length.
    QSet<const void*> wanted;
    wanted.reserve(target.size());
    for (const Row& row : target) {
        wanted.insert(row.key);
    }
    for (qsizetype last = rows_.size() - 1; last >= 0; --last) {
        if (wanted.contains(rows_.at(last).key)) continue;
        qsizetype first = last;
        while (first > 0 && !wanted.contains(rows_.at(first - 1).key)) --first;
        beginRemoveRows(QModelIndex(), static_cast<int>(first), static_cast<int>(last));
        if (!self) return;
        rows_.remove(first, last - first + 1);
        endRemoveRows();
        // cppcheck-suppress identicalConditionAfterEarlyExit ; the call above can delete it
        if (!self) return;
        last = first;
    }
    QList<int> changed_rows;
    QList<int> changed_roles;
    // How many of the rows from `i` on hold each key: a wanted row with none is new.
    QHash<const void*, int> ahead;
    ahead.reserve(rows_.size());
    for (const Row& row : std::as_const(rows_)) ++ahead[row.key];
    for (qsizetype i = 0; i < target.size(); ++i) {
        const int row = static_cast<int>(i);
        if (ahead.value(target.at(i).key) == 0) {
            qsizetype end = i + 1;
            while (end < target.size() && ahead.value(target.at(end).key) == 0) ++end;
            beginInsertRows(QModelIndex(), row, static_cast<int>(end - 1));
            if (!self) return;
            rows_.insert(i, end - i, Row());
            std::copy(target.begin() + i, target.begin() + end, rows_.begin() + i);
            endInsertRows();
            // cppcheck-suppress identicalConditionAfterEarlyExit ; the call above can delete it
            if (!self) return;
            i = end - 1;
            continue;
        }
        --ahead[target.at(i).key];
        if (rows_.at(i).key != target.at(i).key) {
            const qsizetype found = find(rows_, target.at(i).key, i);
            beginMoveRows(QModelIndex(), static_cast<int>(found), static_cast<int>(found), QModelIndex(), row);
            if (!self) return;
            rows_.move(found, i);
            endMoveRows();
            // cppcheck-suppress identicalConditionAfterEarlyExit ; the call above can delete it
            if (!self) return;
        }
        QList<int> changed;
        for (int column = 0; column < roles_.size(); ++column) {
            if (rows_.at(i).values.value(column) != target.at(i).values.value(column)) {
                changed.append(Qt::UserRole + 1 + column);
            }
        }
        if (!changed.isEmpty()) {
            rows_[i].values = target.at(i).values;
            changed_rows.append(row);
            for (const int role : std::as_const(changed))
                if (!changed_roles.contains(role)) changed_roles.append(role);
            emit dataChanged(index(row), index(row), changed);
            if (!self) return;
        }
    }
    if (!changed_rows.isEmpty()) {
        emit rowTextsChanged(changed_rows, changed_roles);
        // cppcheck-suppress identicalConditionAfterEarlyExit ; the call above can delete it
        if (!self) return;
    }
    if (rows_.size() != before) {
        emit countChanged();
    }
}

void RowTableModel::setTableRow(int row, const QList<QVariant>& values) {
    if (row < 0 || row >= rows_.size()) {
        return;
    }
    QList<int> changed;
    for (int column = 0; column < roles_.size(); ++column) {
        if (rows_.at(row).values.value(column) != values.value(column)) {
            changed.append(Qt::UserRole + 1 + column);
        }
    }
    if (!changed.isEmpty()) {
        rows_[row].values = values;
        const QPointer<RowTableModel> self(this);
        emit dataChanged(index(row), index(row), changed);
        if (self) emit rowTextsChanged({row}, changed);
    }
}

ColumnWidths* RowTableModel::widths() {
    if (widths_ == nullptr) widths_ = new ColumnWidths(*this);
    return widths_;
}

void RowTableModel::announceItems(const QSet<const QObject*>& items) {
    if (widths_ == nullptr) return;  // nobody has read a text
    QList<int> changed_rows;
    QList<int> changed_roles;
    for (qsizetype row = 0; row < rows_.size(); ++row) {
        bool of_row = false;
        for (qsizetype column = 0; column < roles_.size(); ++column) {
            const QObject* item = rows_.at(row).values.value(column).value<QObject*>();
            if (item == nullptr || !items.contains(item)) continue;
            of_row = true;
            const int role = Qt::UserRole + 1 + static_cast<int>(column);
            if (!changed_roles.contains(role)) changed_roles.append(role);
        }
        if (of_row) changed_rows.append(static_cast<int>(row));
    }
    if (!changed_rows.isEmpty()) emit rowTextsChanged(changed_rows, changed_roles);
}

}  // namespace edi_app
