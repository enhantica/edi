// SPDX-License-Identifier: BSD-3-Clause
#include "entry_table_model.hpp"

#include <QPointer>
#include <algorithm>

namespace edi_app {

EntryTableModel::EntryTableModel(const QStringList& roles, QObject* parent)
    : RowTableModel(roles + QStringList{"waiting", "refused"}, parent), columns_(roles.size()), fields_(roles) {}

QString EntryTableModel::problem() const {
    const auto refused = std::ranges::find_if(entries_, [](const auto& entry) { return !entry->problem.isEmpty(); });
    return refused == entries_.end() ? QString() : (*refused)->problem;
}

EntryTableModel::Entry* EntryTableModel::entryAt(int row) {
    const void* key = keyAt(row);
    const auto found = std::ranges::find_if(entries_, [&](const auto& entry) { return key != nullptr && rowKey(*entry) == key; });
    return found == entries_.end() ? nullptr : found->get();
}

const void* EntryTableModel::storedKey(int row) const {
    const Entry* entry = entryAt(row);
    return entry != nullptr ? entry->key : keyAt(row);
}

void EntryTableModel::showRows(const QList<Row>& rows) {
    stored_ = rows;
    // What was typed into a row that is no longer in the project goes with it.
    std::erase_if(entries_, [&](const auto& entry) {
        const bool gone = entry->key != nullptr && std::ranges::none_of(stored_, [&](const Row& row) { return row.key == entry->key; });
        if (gone && asking_ == entry.get()) asking_ = nullptr;
        return gone;
    });
    show();
}

void EntryTableModel::show() {
    QList<Row> rows;
    for (const Row& row : stored_) {
        const auto entry = std::ranges::find_if(entries_, [&](const auto& one) { return one->key == row.key; });
        const bool typed = entry != entries_.end();
        rows.append({row.key, (typed ? (*entry)->values : row.values) + QList<QVariant>{typed, typed && !(*entry)->problem.isEmpty()}});
    }
    for (const auto& entry : entries_)
        if (entry->key == nullptr) rows.append({entry.get(), entry->values + QList<QVariant>{true, !entry->problem.isEmpty()}});
    const QPointer<EntryTableModel> self(this);
    setTableRows(rows);
    if (self) emit entriesChanged();
}

int EntryTableModel::addRow() {
    if (direct()) {
        addNow();
        return -1;
    }
    const QList<QVariant> values = newRow();
    if (values.isEmpty()) return -1;
    entries_.push_back(std::make_unique<Entry>(Entry{nullptr, values, false, {}}));
    show();
    return count() - 1;
}

void EntryTableModel::enter(int row, const QString& role, const QString& text) {
    const qsizetype column = fields_.indexOf(role);
    if (column < 0 || keyAt(row) == nullptr) return;
    Entry* entry = entryAt(row);
    if (entry == nullptr && direct()) {
        setRole(row, role, text);
        return;
    }
    if (entry == nullptr) {
        entries_.push_back(std::make_unique<Entry>(Entry{keyAt(row), stored_.at(row).values, false, {}}));
        entry = entries_.back().get();
    }
    entry->values[column] = valueOf(role, text);
    entry->typed = true;
    entry->problem.clear();
    show();
}

bool EntryTableModel::complete(int row) const {
    const Entry* entry = entryAt(row);
    return entry != nullptr && filled(entry->values);
}

bool EntryTableModel::dropRow(int row) {
    const Entry* entry = entryAt(row);
    if (entry == nullptr) return false;
    forget(entry);
    show();
    return true;
}

void EntryTableModel::forget(const Entry* entry) {
    if (asking_ == entry) asking_ = nullptr;
    std::erase_if(entries_, [&](const auto& one) { return one.get() == entry; });
}

bool EntryTableModel::suggested(int row) const {
    const Entry* entry = entryAt(row);
    return entry != nullptr && entry->key == nullptr && suggests();
}

bool EntryTableModel::untouched(int row) const {
    const Entry* entry = entryAt(row);
    return entry != nullptr && entry->key == nullptr && !entry->typed && !suggests();
}

void EntryTableModel::leaveRow(int row) {
    Entry* entry = entryAt(row);
    // A new row that is not complete waits on; Save and a fit say what it lacks.
    if (entry == nullptr || (entry->key == nullptr && entry->typed && !filled(entry->values))) return;
    settle(entry, false);
}

void EntryTableModel::settle(Entry* entry, bool confirmed) {
    if (asking_ != nullptr) return;  // its question is open
    const auto same = std::ranges::find_if(stored_, [&](const Row& row) { return entry->key != nullptr && row.key == entry->key; });
    if ((entry->key == nullptr && !entry->typed && !suggests()) || (same != stored_.end() && same->values == entry->values)) {
        forget(entry);
        show();
        return;
    }
    if (!confirmed) {
        if (const Question ask = question(entry->key, entry->values, entry->typed); !ask.text.isEmpty()) {
            asking_ = entry;
            emit asked(ask.title, ask.text);
            return;
        }
    }
    // Out of the table first: the edit shows the project's rows again, and the new one is among them then.
    const auto at = std::ranges::find_if(entries_, [&](const auto& one) { return one.get() == entry; });
    const auto place = at - entries_.begin();
    std::unique_ptr<Entry> held = std::move(*at);
    entries_.erase(at);
    const QPointer<EntryTableModel> self(this);
    const QString refusal = applyRow(held->key, held->values);
    if (!self) return;
    if (!refusal.isEmpty()) {
        held->problem = tr("Not applied: %1").arg(refusal);
        if (!held->problem.endsWith(QLatin1Char('.'))) held->problem += QLatin1Char('.');
        entries_.insert(entries_.begin() + std::min<std::ptrdiff_t>(place, std::ssize(entries_)), std::move(held));
    }
    show();
}

void EntryTableModel::answer(bool yes) {
    const auto entry = std::ranges::find_if(entries_, [&](const auto& one) { return one.get() == asking_; });
    asking_ = nullptr;
    if (yes && entry != entries_.end()) settle(entry->get(), true);
}

bool EntryTableModel::holdsTyped() const {
    return std::ranges::any_of(entries_, [](const auto& entry) { return entry->key != nullptr || entry->typed; });
}
bool EntryTableModel::leaveAll() {
    const QPointer<EntryTableModel> self(this);
    std::vector<const Entry*> left;
    left.reserve(entries_.size());
    for (const auto& entry : entries_) left.push_back(entry.get());
    for (const Entry* one : left) {
        const auto entry = std::ranges::find_if(entries_, [&](const auto& held) { return held.get() == one; });
        if (entry != entries_.end() && (*entry)->problem.isEmpty()) settle(entry->get(), false);
        if (!self) return false;
    }
    return entries_.empty();
}

}  // namespace edi_app
