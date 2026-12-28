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
    // The title of the question that is open, empty when none is. There is one at a time.
    Q_PROPERTY(QString question READ openQuestion NOTIFY questionChanged)
    // The rows a tutorial's cards still point at: an empty new one stays there until it is no longer among them.
    Q_PROPERTY(QList<int> heldRows READ heldRows WRITE setHeldRows NOTIFY heldRowsChanged)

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
    // The row is checked and applied. A new row nothing was typed into, and which has no suggestion, goes away. Without
    // `may_ask`, a row that has something to ask waits as it is.
    Q_INVOKABLE void leaveRow(int row, bool may_ask = true);
    // A new row goes away, a changed one has the project's values again. False when the row had nothing typed.
    Q_INVOKABLE bool dropRow(int row);
    // Every typed row left, before Save or a fit: false when one of them is still not applied.
    bool leaveAll();
    // Whether a row holds something typed that the project does not have.
    bool holdsTyped() const;
    QString openQuestion() const { return question_; }
    bool asking() const { return !question_.isEmpty(); }
    // Why nothing else goes on while the question is open; empty when none is.
    QString questionRefusal() const;
    // The row that waits for the answer, -1 when the question is about something else or none is open.
    Q_INVOKABLE int askingRow() const;
    QList<int> heldRows() const { return held_; }
    void setHeldRows(const QList<int>& rows);
    // Its notes on a page, which show the question, are there or gone. Once gone, an open question counts as cancelled
    // and a row waits without one.
    Q_INVOKABLE void attend(bool here);
    // The answer to `asked`: applied, or the row waits on.
    Q_INVOKABLE virtual void answer(bool yes);

   signals:
    void entriesChanged();
    void questionChanged();
    void heldRowsChanged();
    // A question before the row is applied (a free parameter it would fix); `answer` gets the choice.
    void asked(const QString& title, const QString& text);

   protected:
    struct Question {
        QString title, text;
    };
    void raise(const Question& question);
    void closeQuestion();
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
    bool untouched(const Entry& entry) const { return entry.key == nullptr && !entry.typed && !suggests(); }
    bool held(const Entry& entry) const;
    void settle(Entry* entry, bool confirmed, bool may_ask = true);
    void show();

    qsizetype columns_ = 0;
    QStringList fields_;
    QList<Row> stored_;
    std::vector<std::unique_ptr<Entry>> entries_;
    const Entry* asking_ = nullptr;
    int notes_ = 0;
    bool unattended_ = false;
    QString question_;
    QList<int> held_;
};

}  // namespace edi_app

#endif  // EDI_APP_ENTRY_TABLE_MODEL_HPP
