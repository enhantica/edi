// SPDX-License-Identifier: BSD-3-Clause
#include "shared_options.hpp"

#include "table_work.hpp"

#include <QFontMetricsF>

#include <algorithm>
#include <utility>

namespace edi_app {

SharedOptions::SharedOptions(QObject* parent, Refusal refusal, Text text)
    : QAbstractListModel(parent), refusal_(std::move(refusal)), text_(std::move(text)) {}

void SharedOptions::setNames(const QStringList& names) {
    if (names == names_) return;
    beginResetModel();
    names_ = names;
    places_.clear();
    indexed_ = false;
    entries_.clear();
    widths_.clear();
    endResetModel();
    ++revision_;
    ++text_revision_;
    ++refusal_revision_;
    emit revisionChanged();
    emit textsChanged();
    emit refusalsChanged();
}

int SharedOptions::place(const QString& name) const {
    ++table_work().name_lookups;
    if (!indexed_) {
        indexed_ = true;
        table_work().names_read += static_cast<std::uint64_t>(names_.size());
        places_.reserve(names_.size());
        for (int row = 0; row < count(); ++row) {
            if (!places_.contains(names_.at(row))) places_.insert(names_.at(row), row);
        }
    }
    return places_.value(name, -1);
}

QString SharedOptions::refusalAt(int row) const {
    if (row < 0 || row >= count() || !refusal_) return {};
    ++table_work().options_read;
    Entry& held = entries_[row];
    if (!held.refusal) {
        ++table_work().options_built;
        held.refusal = refusal_(names_.at(row));
    }
    return *held.refusal;
}

qreal SharedOptions::widest(const QByteArray& role, const QFont& font, int sample) const {
    const QString key = QString::fromUtf8(role) + QLatin1Char('/') + font.key();
    if (const auto held = widths_.constFind(key); held != widths_.constEnd()) return *held;
    const QFontMetricsF metrics(font);
    const int number = roleNames().key(role, Qt::DisplayRole);
    qreal widest = 0.0;
    for (int row = 0; row < std::min(sample, count()); ++row) {
        ++table_work().texts_measured;
        widest = std::max(widest, metrics.horizontalAdvance(data(index(row), number).toString()));
    }
    widths_.insert(key, widest);
    return widest;
}

void SharedOptions::textsForgotten() {
    widths_.clear();
    ++text_revision_;
}

void SharedOptions::forgetTexts() {
    bool any = false;
    for (Entry& held : entries_) {
        any = any || held.text.has_value();
        held.text.reset();
        held.watch.reset();
    }
    if (!any) return;
    textsForgotten();
    emit dataChanged(index(0), index(count() - 1), {TextRole});
    emit textsChanged();
}

void SharedOptions::forgetRefusals() {
    bool any = false;
    for (Entry& held : entries_) {
        any = any || held.refusal.has_value();
        held.refusal.reset();
    }
    if (!any) return;
    ++refusal_revision_;
    emit refusalsChanged();
}

void SharedOptions::forget(const QString& name) {
    const int row = place(name);
    const auto held = entries_.find(row);
    if (held == entries_.end() || !held->text) return;
    held->text.reset();
    held->watch.reset();
    textsForgotten();
    emit dataChanged(index(row), index(row), {TextRole});
    emit textsChanged();
}

QVariant SharedOptions::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() >= count()) return {};
    const int row = index.row();
    switch (role) {
        case Qt::DisplayRole:
        case NameRole: ++table_work().options_read; return names_.at(row);
        case TextRole: {
            ++table_work().options_read;
            if (!text_) return names_.at(row);
            Entry& held = entries_[row];
            if (!held.text) {
                ++table_work().options_built;
                held.watch = std::make_shared<QObject>();
                held.text = text_(names_.at(row), held.watch.get());
            }
            return *held.text;
        }
        default: return {};
    }
}

QHash<int, QByteArray> SharedOptions::roleNames() const {
    return {{NameRole, "name"}, {TextRole, "text"}};
}

}  // namespace edi_app
