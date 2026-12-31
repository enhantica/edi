// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SEEN_VALUES_MODEL_HPP
#define EDI_APP_SEEN_VALUES_MODEL_HPP

#include <QHash>

#include "row_table_model.hpp"

namespace edi_app {

// Rows with a few values that cost a conversion or a calculation and are only looked at. A table reads them through its
// roles, which give the values last told and never work one out: a row made or bound again out of sight costs nothing.
// The table is told of new ones while it is on screen, and of all of them each time it comes on screen, before its first
// frame there. The group sets `contentShown` (CategoryGroup). `get` gives the value as it is now to anyone who asks by
// name. The other roles are the rows' own.
class SeenValuesModel : public RowTableModel {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(bool contentShown READ contentShown WRITE setContentShown NOTIFY contentShownChanged)

   public:
    QVariant data(const QModelIndex& index, int role) const override;
    bool contentShown() const { return content_shown_; }
    void setContentShown(bool shown);

   signals:
    void contentShownChanged();

   protected:
    using Values = QHash<const void*, QList<QVariant>>;  // by a row's key, one for each seen role
    // The seen roles stand one after another in `roles`, `first` naming the first of `length`.
    SeenValuesModel(const QStringList& roles, const QString& first, int length, QObject* parent);
    // The values of every row, of the project as it is now.
    virtual Values seenValues() const = 0;
    // Around the rows' own update after a change of the project: first the values held are out of date, then the table
    // is told of the new ones, `at_once` for values that cost nothing.
    void seenValuesOutdated() { due_ = true; }
    void tellSeenValues(bool at_once = false);
    QVariant roleValue(int row, int column) const override;

   private:
    // The seen value a column holds, -1 for one of the rows' own.
    int seenIndex(int column) const { return column >= first_ && column < first_ + length_ ? column - first_ : -1; }
    void tell(bool all);
    const Values& current() const;

    int first_;
    int length_;
    bool content_shown_ = false;
    mutable bool due_ = true;
    mutable Values values_;
    Values told_;  // what the table shows
};

}  // namespace edi_app

#endif  // EDI_APP_SEEN_VALUES_MODEL_HPP
