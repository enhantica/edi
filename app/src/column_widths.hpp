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
// inserted, removed or moved takes its widths with it. It says so once for each change that puts a kept width out of date,
// and the table asks again when it is at rest (DataTable.widthsTaken).
class ColumnWidths : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("A table model keeps its own.")
    // Goes up when a row is new or shows another text in a column that was asked for.
    Q_PROPERTY(int revision READ revision NOTIFY revisionChanged)

   public:
    explicit ColumnWidths(RowTableModel& model);

    int revision() const { return revision_; }
    // Whether no table has asked yet.
    bool empty() const { return columns_.empty(); }
    // The widest text of a role, in `font`.
    double textWidth(const QString& role, const QFont& font);
    // That text itself, the first of the widest. It is kept with its width: asking again reads no row.
    Q_INVOKABLE QString widestText(const QString& role, const QFont& font);
    // The same for a role of parameters: `textOf` gives a row's text, `widthOf` the width a text needs, measured in
    // `font`.
    Q_INVOKABLE double numberWidth(const QString& role, const QFont& font, const QJSValue& textOf, const QJSValue& widthOf);
    // For the tests, both since the start: the texts read, one for each row and column, and the texts measured.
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
        std::vector<int> unread;    // those rows
        int widest = -1;            // its row among those read, -1 to look for it
        int named = -1;             // the row `name` is the text of, not kept for numbers
        QString name;
    };
    // The kept column, its unread rows read; a role keeps those of its last two fonts.
    Column& column(const QString& role, const QFont& font, bool number, const QJSValue& textOf, const QJSValue& widthOf);
    void readRows(Column& column, const QJSValue& textOf, const QJSValue& widthOf);
    // The rows a column names, each at the place `place` gives it, -1 for one that went.
    template <typename Place>
    static void renumber(Column& column, const Place& place);
    void announce(bool stale);

    RowTableModel& model_;
    std::vector<Column> columns_;
    int revision_ = 0;
    int rows_read_ = 0;
    int texts_measured_ = 0;
};

}  // namespace edi_app

#endif  // EDI_APP_COLUMN_WIDTHS_HPP
