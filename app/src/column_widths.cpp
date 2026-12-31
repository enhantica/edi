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
#include <numeric>
#include <utility>

namespace edi_app {

namespace {
constexpr float unread_width = std::numeric_limits<float>::quiet_NaN();
}

ColumnWidths::ColumnWidths(RowTableModel& model) : QObject(&model), model_(model) {
    connect(&model, &QAbstractItemModel::rowsInserted, this, [this](const QModelIndex&, int first, int last) {
        const int count = last - first + 1;
        for (Column& column : columns_) {
            renumber(column, [&](int row) { return row < first ? row : row + count; });
            column.widths.insert(column.widths.begin() + first, static_cast<std::size_t>(count), unread_width);
            for (int row = first; row <= last; ++row) column.unread.push_back(row);
        }
        announce(!columns_.empty());
    });
    connect(&model, &QAbstractItemModel::rowsRemoved, this, [this](const QModelIndex&, int first, int last) {
        for (Column& column : columns_) {
            renumber(column, [&](int row) { return row < first ? row : row > last ? row - (last - first + 1) : -1; });
            column.widths.erase(column.widths.begin() + first, column.widths.begin() + last + 1);
        }
    });
    connect(&model, &QAbstractItemModel::rowsMoved, this, [this](const QModelIndex&, int first, int last, const QModelIndex&, int to) {
        const int count = last - first + 1;
        const bool up = to < first;
        for (Column& column : columns_) {
            renumber(column, [&](int row) {
                if (row >= first && row <= last) return up ? row - first + to : row - first + to - count;
                if (up) return row >= to && row < first ? row + count : row;
                return row > last && row < to ? row - count : row;
            });
            const auto begin = column.widths.begin();
            if (up) std::rotate(begin + to, begin + first, begin + last + 1);
            else std::rotate(begin + first, begin + last + 1, begin + to);
        }
    });
    connect(&model, &QAbstractItemModel::modelReset, this, [this] {
        const bool asked = !columns_.empty();
        columns_.clear();
        announce(asked);
    });
    connect(&model, &RowTableModel::rowTextsChanged, this, [this](const QHash<int, QList<int>>& rows_by_role) {
        bool stale = false;
        for (Column& column : columns_) {
            for (const int row : rows_by_role.value(column.role)) {
                stale = true;  // also where it waits already: the table's rest starts again
                float& width = column.widths[static_cast<std::size_t>(row)];
                if (std::isnan(width)) continue;
                width = unread_width;
                column.unread.push_back(row);
                if (row == column.widest) column.widest = -1;
                if (row == column.named) column.named = -1;
            }
        }
        announce(stale);
    });
}

template <typename Place>
void ColumnWidths::renumber(Column& column, const Place& place) {
    for (int& row : column.unread) row = place(row);
    std::erase(column.unread, -1);
    if (column.widest >= 0) column.widest = place(column.widest);
    if (column.named >= 0) column.named = place(column.named);
}

void ColumnWidths::announce(bool stale) {
    if (!stale) return;
    ++revision_;
    emit revisionChanged();
}

double ColumnWidths::textWidth(const QString& role, const QFont& font) {
    const Column& kept = column(role, font, false, {}, {});
    return kept.widest < 0 ? 0.0 : double(kept.widths[static_cast<std::size_t>(kept.widest)]);
}

QString ColumnWidths::widestText(const QString& role, const QFont& font) {
    Column& kept = column(role, font, false, {}, {});
    if (kept.widest < 0) return {};
    if (kept.named != kept.widest) {  // another row became the widest because that one went or got narrower
        ++rows_read_;
        kept.name = model_.text(kept.widest, role);
        kept.named = kept.widest;
    }
    return kept.name;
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
        Column fresh{id, number, font, std::vector<float>(static_cast<std::size_t>(model_.count()), unread_width), {}, -1, -1, {}};
        fresh.unread.resize(fresh.widths.size());
        std::iota(fresh.unread.begin(), fresh.unread.end(), 0);
        columns_.push_back(std::move(fresh));
        found = std::prev(columns_.end());
    }
    if (!found->unread.empty()) readRows(*found, textOf, widthOf);
    // The only search through all kept widths: at the first reading, and when the widest row went or has another text.
    if (found->widest < 0 && !found->widths.empty())
        found->widest = static_cast<int>(std::distance(found->widths.begin(), std::ranges::max_element(found->widths)));
    return *found;
}

void ColumnWidths::readRows(Column& column, const QJSValue& textOf, const QJSValue& widthOf) {
    const QString role = QString::fromUtf8(model_.roleNames().value(column.role));
    const QFontMetricsF metrics(column.font);
    QHash<QString, float> known;  // many rows have one text, an occupancy of 1
    float most = column.widest < 0 ? -1.0F : column.widths[static_cast<std::size_t>(column.widest)];
    for (const int row : column.unread) {
        ++rows_read_;
        QString text;
        if (column.number) {
            text = textOf.call({QJSValue(row)}).toString();
        } else {
            text = model_.text(row, role);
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
        column.widths[static_cast<std::size_t>(row)] = *width;
        if (*width <= most) continue;
        most = *width;
        if (column.widest >= 0) column.widest = row;
        if (column.number) continue;
        column.named = row;
        column.name = text;
    }
    column.unread.clear();
}

}  // namespace edi_app
