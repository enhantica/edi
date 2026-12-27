// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_ENTRY_TABLE_MODEL_HPP
#define EDI_APP_ENTRY_TABLE_MODEL_HPP

#include <memory>
#include <vector>

#include "row_table_model.hpp"

namespace edi_app {

// A table whose rows are checked when they are complete and left, not while they are typed (the owner, 2026-12-26; edi
// ADR-0024). Add makes a waiting row after the project's own; what is typed into it, or into a row of the project, is
// kept here and changes nothing: it is not saved, calculated or in Undo. leaveRow checks the whole row and applies it
// as one edit. A row that cannot be applied keeps its text and is red, with the reason in `problem`. The two last roles
// are `waiting` and `refused`.
class EntryTableModel : public RowTableModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a project")
    // Why the first red row was not applied, for below the table; empty when none is red.
    Q_PROPERTY(QString problem READ problem NOTIFY entriesChanged)

   public:
    EntryTableModel(const QStringList& roles, QObject* parent);

    QString problem() const;
    // The new row's place, or -1 when there is nothing to add.
    Q_INVOKABLE int addRow();
    // The text typed into one field.
    Q_INVOKABLE void enter(int row, const QString& role, const QString& text);
    // Whether every field a row needs is filled in.
    Q_INVOKABLE bool complete(int row) const;
    // A new row that came with a suggestion: complete before anything is typed.
    Q_INVOKABLE bool suggested(int row) const;
    // A new row nothing was typed into, and which has no suggestion: it goes away when it is left.
    Q_INVOKABLE bool untouched(int row) const;
    // The row is checked and applied. A new row nothing was typed into, and which has no suggestion, goes away.
    Q_INVOKABLE void leaveRow(int row);
    // A new row goes away, a changed one has the project's values again. False when the row had nothing typed.
    Q_INVOKABLE bool dropRow(int row);
    // Every typed row left, before Save or a fit: false when one of them is still not applied.
    bool leaveAll();
    // Whether a row holds something typed that the project does not have.
    bool holdsTyped() const;
    // Whether a row waits for the answer to its question.
    bool asking() const { return asking_ != nullptr; }
    // The answer to `asked`: applied, or the row waits on.
    Q_INVOKABLE virtual void answer(bool yes);

   signals:
    void entriesChanged();
    // A question before the row is applied (a free parameter it would fix); `answer` gets the choice.
    void asked(const QString& title, const QString& text);

   protected:
    struct Question {
        QString title, text;
    };
    // The project's rows, without the two last roles.
    void showRows(const QList<Row>& rows);
    // The project's own object of a row; null for a waiting one.
    const void* storedKey(int row) const;
    // Whether the assistant works a control now: its edit is made at once, through setRole and addNow.
    virtual bool direct() const { return false; }
    virtual void addNow() {}
    // What a new row starts with; empty when none can be added.
    virtual QList<QVariant> newRow() = 0;
    // Whether a new row nobody typed into is applied as it is.
    virtual bool suggests() const { return false; }
    virtual bool filled(const QList<QVariant>& values) const = 0;
    // The text of a field as its value; text the field cannot take stays text, and applyRow refuses it.
    virtual QVariant valueOf(const QString& role, const QString& text) const = 0;
    // What to ask before the row is applied; `typed`: the user wrote it, it is no suggestion. Empty: nothing.
    virtual Question question(const void* /*key*/, const QList<QVariant>& /*values*/, bool /*typed*/) { return {}; }
    // One edit with the whole row; `key` null adds it. Why not, or empty.
    virtual QString applyRow(const void* key, const QList<QVariant>& values) = 0;

   private:
    struct Entry {
        const void* key = nullptr;  // the project's object; null for a new row
        QList<QVariant> values;
        bool typed = false;
        QString problem;
    };
    const void* rowKey(const Entry& entry) const { return entry.key != nullptr ? entry.key : &entry; }
    Entry* entryAt(int row);
    const Entry* entryAt(int row) const { return const_cast<EntryTableModel*>(this)->entryAt(row); }
    void forget(const Entry* entry);
    void settle(Entry* entry, bool confirmed);
    void show();

    qsizetype columns_ = 0;
    QStringList fields_;
    QList<Row> stored_;
    std::vector<std::unique_ptr<Entry>> entries_;
    const Entry* asking_ = nullptr;
};

}  // namespace edi_app

#endif  // EDI_APP_ENTRY_TABLE_MODEL_HPP
