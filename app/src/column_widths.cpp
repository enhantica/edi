// SPDX-License-Identifier: BSD-3-Clause
#include "column_widths.hpp"

#include "row_table_model.hpp"

#include <QFontMetricsF>
#include <QHash>
#include <QtQml/qqmlinfo.h>

#include <algorithm>
#include <cmath>
#include <iterator>
#include <limits>

namespace edi_app {

namespace {
constexpr float unread_width = std::numeric_limits<float>::quiet_NaN();
}

ColumnWidths::ColumnWidths(RowTableModel& model) : QObject(&model), model_(model) {
    connect(&model, &QAbstractItemModel::rowsInserted, this, [this](const QModelIndex&, int first, int last) {
        for (Column& column : columns_) {
            column.widths.insert(column.widths.begin() + first, static_cast<std::size_t>(last - first + 1), unread_width);
            column.unread = true;
        }
        changed();
    });
    connect(&model, &QAbstractItemModel::rowsRemoved, this, [this](const QModelIndex&, int first, int last) {
        for (Column& column : columns_) {
            column.widths.erase(column.widths.begin() + first, column.widths.begin() + last + 1);
            column.widest = -1;
        }
        changed();
    });
    connect(&model, &QAbstractItemModel::rowsMoved, this, [this](const QModelIndex&, int first, int last, const QModelIndex&, int to) {
        for (Column& column : columns_) {
            const auto row = column.widths.begin();
            if (to < first) std::rotate(row + to, row + first, row + last + 1);
            else std::rotate(row + first, row + last + 1, row + to);
            column.widest = -1;
        }
        changed();
    });
    connect(&model, &QAbstractItemModel::modelReset, this, [this] {
        columns_.clear();
        changed();
    });
    connect(&model, &RowTableModel::rowTextsChanged, this, [this](const QList<int>& rows, const QList<int>& roles) {
        for (Column& column : columns_) {
            if (!roles.contains(column.role)) continue;
            for (const int row : rows) column.widths[static_cast<std::size_t>(row)] = unread_width;
            column.unread = true;
        }
        changed();
    });
}

void ColumnWidths::changed() {
    ++revision_;
    emit revisionChanged();
}

double ColumnWidths::textWidth(const QString& role, const QFont& font) {
    const Column& kept = column(role, font, false, {}, {});
    return kept.widest < 0 ? 0.0 : double(kept.widths[static_cast<std::size_t>(kept.widest)]);
}

QString ColumnWidths::widestText(const QString& role, const QFont& font) {
    const int row = column(role, font, false, {}, {}).widest;
    return row < 0 ? QString() : model_.text(row, role);
}

double ColumnWidths::numberWidth(const QString& role, const QFont& font, const QJSValue& textOf, const QJSValue& widthOf) {
    const Column& kept = column(role, font, true, textOf, widthOf);
    return kept.widest < 0 ? 0.0 : double(kept.widths[static_cast<std::size_t>(kept.widest)]);
}

ColumnWidths::Column& ColumnWidths::column(const QString& role, const QFont& font, bool number, const QJSValue& textOf,
                                           const QJSValue& widthOf) {
    const int id = model_.roleNames().key(role.toUtf8(), -1);
    const auto of_role = [&](const Column& column) { return column.role == id && column.number == number; };
    auto found = std::ranges::find_if(columns_, [&](const Column& column) { return of_role(column) && column.font == font; });
    if (found == columns_.end()) {
        if (std::ranges::count_if(columns_, of_role) > 1) columns_.erase(std::ranges::find_if(columns_, of_role));
        columns_.push_back({id, number, font, std::vector<float>(static_cast<std::size_t>(model_.count()), unread_width), true, -1});
        found = std::prev(columns_.end());
    }
    if (found->unread) readRows(*found, textOf, widthOf);
    if (found->widest < 0 && !found->widths.empty())
        found->widest = static_cast<int>(std::distance(found->widths.begin(), std::ranges::max_element(found->widths)));
    return *found;
}

void ColumnWidths::readRows(Column& column, const QJSValue& textOf, const QJSValue& widthOf) {
    const QString role = QString::fromUtf8(model_.roleNames().value(column.role));
    const QFontMetricsF metrics(column.font);
    QHash<QString, float> known;  // many rows have one text, an occupancy of 1
    for (std::size_t row = 0; row < column.widths.size(); ++row) {
        if (!std::isnan(column.widths[row])) continue;
        ++rows_read_;
        QString text;
        if (column.number) {
            text = textOf.call({QJSValue(static_cast<int>(row))}).toString();
        } else {
            text = model_.text(static_cast<int>(row), role);
        }
        auto width = known.constFind(text);
        if (width == known.constEnd()) {
            ++texts_measured_;
            if (column.number) {
                const QJSValue measured = widthOf.call({QJSValue(text)});
                if (measured.isError()) qmlWarning(this) << measured.toString();
                width = known.insert(text, measured.isNumber() ? static_cast<float>(measured.toNumber()) : 0.0F);
            } else {
                width = known.insert(text, static_cast<float>(metrics.horizontalAdvance(text)));
            }
        }
        column.widths[row] = *width;
    }
    column.unread = false;
    column.widest = -1;
}

}  // namespace edi_app
