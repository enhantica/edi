// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_SEEN_VALUES_MODEL_HPP
#define EDI_APP_SEEN_VALUES_MODEL_HPP

#include <QHash>

#include "row_table_model.hpp"

namespace edi_app {

// Rows with a few values that cost a conversion or a calculation and are only looked at. They are worked out when one is
// read for the first time after a change, so nobody reads an old one, and the table is told of them only while it is on
// screen: hidden, it does not ask. The group sets `contentShown` (CategoryGroup), and the values are there with its first
// frame. The other roles are the rows' own.
class SeenValuesModel : public RowTableModel {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(bool contentShown READ contentShown WRITE setContentShown NOTIFY contentShownChanged)

   public:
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
    const Values& current() const;

    int first_;
    int length_;
    bool content_shown_ = false;
    mutable bool due_ = true;
    mutable Values values_;
    Values told_;  // as the table last heard
};

}  // namespace edi_app

#endif  // EDI_APP_SEEN_VALUES_MODEL_HPP
