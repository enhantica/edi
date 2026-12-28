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
    bool unasked = false;
    std::erase_if(entries_, [&](const auto& entry) {
        const bool gone = entry->key != nullptr && std::ranges::none_of(stored_, [&](const Row& row) { return row.key == entry->key; });
        unasked = unasked || (gone && asking_ == entry.get());
        return gone;
    });
    const QPointer<EntryTableModel> self(this);
    if (unasked) closeQuestion();
    if (self) show();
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
    const QVariant value = valueOf(role, text);
    // The question was about the row as it was.
    if (asking_ == entry && entry->values.at(column) != value) closeQuestion();
    entry->values[column] = value;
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
    const bool unasked = asking_ == entry;
    std::erase_if(entries_, [&](const auto& one) { return one.get() == entry; });
    if (unasked) closeQuestion();
}

bool EntryTableModel::suggested(int row) const {
    const Entry* entry = entryAt(row);
    return entry != nullptr && entry->key == nullptr && suggests();
}

int EntryTableModel::askingRow() const {
    for (int row = 0; asking_ != nullptr && row < count(); ++row)
        if (entryAt(row) == asking_) return row;
    return -1;
}

QString EntryTableModel::questionRefusal() const { return asking() ? tr("Answer the question \"%1\" first").arg(question_) : QString(); }

void EntryTableModel::raise(const Question& question) {
    question_ = question.title;
    emit questionChanged();
    emit asked(question.title, question.text);
}

void EntryTableModel::closeQuestion() {
    asking_ = nullptr;
    if (question_.isEmpty()) return;
    question_.clear();
    emit questionChanged();
}

bool EntryTableModel::held(const Entry& entry) const {
    return untouched(entry) && std::ranges::any_of(held_, [&](int row) { return entryAt(row) == &entry; });
}

void EntryTableModel::setHeldRows(const QList<int>& rows) {
    if (rows == held_) return;
    std::vector<const Entry*> kept;
    for (const auto& entry : entries_)
        if (held(*entry)) kept.push_back(entry.get());
    held_ = rows;
    std::erase_if(kept, [this](const Entry* entry) { return held(*entry); });
    for (const Entry* entry : kept) forget(entry);
    const QPointer<EntryTableModel> self(this);
    if (!kept.empty()) show();
    if (self) emit heldRowsChanged();
}

void EntryTableModel::leaveRow(int row, bool may_ask) {
    Entry* entry = entryAt(row);
    // A new row that is not complete waits on; Save and a fit say what it lacks.
    if (entry == nullptr || (entry->key == nullptr && entry->typed && !filled(entry->values))) return;
    settle(entry, false, may_ask);
}

void EntryTableModel::settle(Entry* entry, bool confirmed, bool may_ask) {
    if (asking() || held(*entry)) return;
    const auto same = std::ranges::find_if(stored_, [&](const Row& row) { return entry->key != nullptr && row.key == entry->key; });
    if ((entry->key == nullptr && !entry->typed && !suggests()) || (same != stored_.end() && same->values == entry->values)) {
        forget(entry);
        show();
        return;
    }
    if (!confirmed) {
        if (const Question ask = question(entry->key, entry->values, entry->typed); !ask.text.isEmpty()) {
            if (unattended_ || !may_ask) return;  // the row waits
            asking_ = entry;
            raise(ask);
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
    Entry* const answered = entry == entries_.end() ? nullptr : entry->get();
    const QPointer<EntryTableModel> self(this);
    closeQuestion();
    if (self && yes && answered != nullptr) settle(answered, true);
}

bool EntryTableModel::holdsTyped() const {
    return std::ranges::any_of(entries_, [](const auto& entry) { return entry->key != nullptr || entry->typed; });
}

void EntryTableModel::attend(bool here) {
    notes_ += here ? 1 : -1;
    unattended_ = notes_ <= 0;
    if (unattended_ && asking()) answer(false);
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
    return std::ranges::all_of(entries_, [this](const auto& entry) { return held(*entry); });
}

}  // namespace edi_app
