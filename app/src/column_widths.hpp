// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_COLUMN_WIDTHS_HPP
#define EDI_APP_COLUMN_WIDTHS_HPP

#include <QFont>
#include <QJSValue>
#include <QList>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <vector>

namespace edi_app {

class RowTableModel;

// How wide each row's text is in a column, kept beside the model that holds the texts (edi ADR-0105). A row is read when
// a table asks for a column it has no width of yet: all rows once, then only those the model says have changed. A row
// inserted, removed or moved takes its widths with it.
class ColumnWidths : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("A table model keeps its own.")
    // Goes up with every change of the rows: a binding on it asks again.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)

   public:
    explicit ColumnWidths(RowTableModel& model);

    int revision() const { return revision_; }
    // Whether no table has asked yet.
    bool empty() const { return columns_.empty(); }
    // The widest text of a role, in `font`.
    double textWidth(const QString& role, const QFont& font);
    // That text itself, the first of the widest.
    Q_INVOKABLE QString widestText(const QString& role, const QFont& font);
    // The same for a role of parameters: `textOf` gives a row's text, `widthOf` the width a text needs, measured in
    // `font`.
    Q_INVOKABLE double numberWidth(const QString& role, const QFont& font, const QJSValue& textOf, const QJSValue& widthOf);
    // For the tests, both since the start: the rows read, one for each column, and the texts measured.
    Q_INVOKABLE int rowsRead() const { return rows_read_; }
    Q_INVOKABLE int textsMeasured() const { return texts_measured_; }

   signals:
    void revisionChanged();

   private:
    struct Column {
        int role = 0;
        bool number = false;
        QFont font;
        std::vector<float> widths;  // NaN for a row to read
        bool unread = true;         // some row is
        int widest = -1;            // its row, -1 to look for it
    };
    // The kept column, its unread rows read; a role keeps those of its last two fonts.
    Column& column(const QString& role, const QFont& font, bool number, const QJSValue& textOf, const QJSValue& widthOf);
    void readRows(Column& column, const QJSValue& textOf, const QJSValue& widthOf);
    void changed();

    RowTableModel& model_;
    std::vector<Column> columns_;
    int revision_ = 0;
    int rows_read_ = 0;
    int texts_measured_ = 0;
};

}  // namespace edi_app

#endif  // EDI_APP_COLUMN_WIDTHS_HPP
