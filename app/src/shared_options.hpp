// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SHARED_OPTIONS_HPP
#define EDI_APP_SHARED_OPTIONS_HPP

#include <QAbstractListModel>
#include <QFont>
#include <QHash>
#include <QList>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>
#include <functional>
#include <memory>
#include <optional>

namespace edi_app {

// The choices the pickers of a table's rows share (ADR-0172): the table's model makes one, every row's picker shows it.
// The names are the model's own; a row finds its place by an index. An entry's text and refusal are made when it is
// first asked for them and kept until they change; a closed picker asks for its own entry's text only. Roles: `name` and
// `text` (what the search reads, the name unless the table has another). Why an entry cannot be chosen is no role: a list
// reads every role of an entry it touches.
class SharedOptions : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Belongs to a table's model")
    Q_PROPERTY(int count READ count NOTIFY revisionChanged)
    Q_PROPERTY(QStringList names READ names NOTIFY revisionChanged)
    // Counts the changes of the names: what holds an answer of `place` asks again.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)
    // Counts the times the refusals may have changed: what holds one asks again.
    Q_PROPERTY(int refusalRevision READ refusalRevision NOTIFY refusalsChanged)
    // Counts the changes of the names and of the texts: what a search found is looked for again.
    Q_PROPERTY(int textRevision READ textRevision NOTIFY textsChanged)

   public:
    enum Role { NameRole = Qt::UserRole + 1, TextRole };
    // An entry's text or refusal, by its name. What the text is made of can be followed through `entry`, which lives as
    // long as that text: connect a change to `forget(name)` with it as the context.
    using Text = std::function<QString(const QString& name, QObject* entry)>;
    using Refusal = std::function<QString(const QString& name)>;

    explicit SharedOptions(QObject* parent, Refusal refusal = {}, Text text = {});

    int count() const { return static_cast<int>(names_.size()); }
    const QStringList& names() const { return names_; }
    int revision() const { return revision_; }
    int textRevision() const { return text_revision_; }
    int refusalRevision() const { return refusal_revision_; }
    void setNames(const QStringList& names);
    // The first entry of that name, -1 for none.
    Q_INVOKABLE int place(const QString& name) const;
    Q_INVOKABLE QString nameAt(int row) const { return names_.value(row); }
    // Why the entry cannot be chosen, empty when it can.
    Q_INVOKABLE QString refusalAt(int row) const;
    // The width of the longest of the first `sample` entries in a role: measured once for a font, for every row's
    // picker, and again after a change of the names or the texts.
    qreal widest(const QByteArray& role, const QFont& font, int sample) const;
    // Every text, or every refusal, is made anew when next asked for.
    void forgetTexts();
    void forgetRefusals();
    void forget(const QString& name);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override { return parent.isValid() ? 0 : count(); }
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

   signals:
    void revisionChanged();
    void textsChanged();
    void refusalsChanged();

   private:
    struct Entry {
        std::optional<QString> text, refusal;
        std::shared_ptr<QObject> watch;
    };
    void textsForgotten();

    Refusal refusal_;
    Text text_;
    QStringList names_;
    int revision_ = 0, text_revision_ = 0, refusal_revision_ = 0;
    mutable QHash<QString, int> places_;
    mutable bool indexed_ = false;
    mutable QHash<int, Entry> entries_;
    mutable QHash<QString, qreal> widths_;
};

}  // namespace edi_app

#endif  // EDI_APP_SHARED_OPTIONS_HPP
