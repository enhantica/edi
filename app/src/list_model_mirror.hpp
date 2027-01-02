// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_LIST_MODEL_MIRROR_HPP
#define EDI_APP_LIST_MODEL_MIRROR_HPP

#include <QAbstractListModel>
#include <QList>
#include <QPointer>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace edi_app {

// One list that shows another list model's rows, whichever model that is: a view bound to it keeps its delegates when
// the source becomes another block's list of the same kind (the next experiment's peak fields), and only the rows that
// differ are inserted or removed; the others are announced as changed, so each delegate reads its new row (ADR-0102
// rule 2). The source's own changes pass through as they are. Every source is expected to have the same roles.
// While `held` (its table is not shown) the source's changes are only noted; when released the views catch up once, as
// to a new source: rows inserted or removed for the new count, then the rows they share announced changed.
// A view that makes rows ahead remembers the number of the one under way. Qt does not correct it when rows come or go,
// so the view waits for a row that is no more and warns when it is cleared. The mirror takes that row back from its
// `view` before each such change, and the view asks for it anew.
class ListModelMirror : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QAbstractItemModel* source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool held READ held WRITE setHeld NOTIFY heldChanged)
    Q_PROPERTY(QQuickItem* view READ view WRITE setView NOTIFY viewChanged)

   public:
    explicit ListModelMirror(QObject* parent = nullptr) : QAbstractListModel(parent) {}
    QAbstractItemModel* source() const { return source_; }
    void setSource(QAbstractItemModel* source);
    int count() const { return rowCount(); }
    bool held() const { return held_; }
    void setHeld(bool held);
    QQuickItem* view() const { return view_; }
    void setView(QQuickItem* view);

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    QHash<int, QByteArray> roleNames() const override;

   signals:
    void sourceChanged();
    void countChanged();
    void heldChanged();
    void viewChanged();

   private:
    void follow();
    void catchUp();
    void takeBackRowUnderWay() const;
    // A source change while held: noted, not passed on.
    bool skip() {
        if (held_) stale_ = true;
        return held_;
    }
    // The start of a structural change: passed on unless held. Its end is passed on only if its start was, so the views
    // always see whole changes even when the mirror is held or released in between.
    bool begin() {
        ++changing_;
        const bool pass = !skip();
        if (pass) {
            ++open_;
            takeBackRowUnderWay();
        }
        return pass;
    }
    bool end() {
        if (changing_ > 0) --changing_;
        if (open_ == 0) return false;
        --open_;
        return true;
    }
    // A change the views were not told of has ended; released meanwhile, the mirror catches up now.
    void caughtUp() {
        stale_ = true;
        if (!held_ && changing_ == 0) catchUp();
    }
    QPointer<QAbstractItemModel> source_;
    QPointer<QQuickItem> view_;
    // The rows the mirror's views were told of, kept here rather than asked of the source: a source destroyed under the
    // mirror has no rows to ask about, and its views still hold delegates for them.
    int rows_ = 0;
    QHash<int, QByteArray> roles_;
    QList<QMetaObject::Connection> connections_;
    bool held_ = false;
    bool stale_ = false;
    int changing_ = 0;  // structural changes the source has started and not finished
    int open_ = 0;      // of those, the ones passed on to the views
};

}  // namespace edi_app

#endif  // EDI_APP_LIST_MODEL_MIRROR_HPP
