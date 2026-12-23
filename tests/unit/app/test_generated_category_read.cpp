// SPDX-License-Identifier: BSD-3-Clause
// What a generated category reads from a block's text, as plain text for its Qt Quick cases.
#include <QtQml/qqml.h>

#include <QCoreApplication>
#include <QObject>
#include <QQmlListProperty>
#include <QStringList>
#include <QVariantMap>
#include <string>

#include "block_text.hpp"
#include "generated_category.hpp"
#include "option_list_model.hpp"

class GeneratedCategoryReader final : public QObject {
    Q_OBJECT

    static QString options(edi_app::GeneratedCategory& category) {
        QQmlListProperty<edi_app::OptionListModel> held = category.options();
        QStringList shown;
        for (qsizetype i = 0; i < held.count(&held); ++i) {
            const edi_app::OptionListModel* model = held.at(&held, i);
            QStringList tokens;
            for (int row = 0; model != nullptr && row < model->count(); ++row)
                tokens.append(model->tokenAt(row));
            shown.append(tokens.join(','));
        }
        return shown.join('|');
    }

   public:
    using QObject::QObject;

    // One entry per item, joined with "|"; one line per row.
    Q_INVOKABLE QVariantMap read(const QString& text, const QString& id) const {
        edi_app::BlockText block([text] { return text.toStdString(); }, nullptr);
        edi_app::GeneratedCategory category;
        category.setCategoryId(id);
        category.setSource(&block);
        QStringList rows;
        for (int row = 0; row < category.rowCount(); ++row) {
            QStringList values;
            for (int column = 0; column < category.names().size(); ++column)
                values.append(category.value(row, column));
            rows.append(values.join('|'));
        }
        return {{"loop", category.loop()},
                {"output", category.output()},
                {"names", category.names().join('|')},
                {"labels", category.labels().join('|')},
                {"units", category.units().join('|')},
                {"kinds", category.kinds().join('|')},
                {"setByProgram", category.setByProgram().join('|')},
                {"options", options(category)},
                {"rows", rows.join('\n')}};
    }

    // Whether the first item has the same options object after the block's text is another one.
    Q_INVOKABLE bool keepsOptions(const QString& first, const QString& second,
                                  const QString& id) const {
        edi_app::BlockText before([first] { return first.toStdString(); }, nullptr);
        edi_app::BlockText after([second] { return second.toStdString(); }, nullptr);
        edi_app::GeneratedCategory category;
        const auto held = [&category]() -> edi_app::OptionListModel* {
            QQmlListProperty<edi_app::OptionListModel> list = category.options();
            return list.count(&list) > 0 ? list.at(&list, 0) : nullptr;
        };
        category.setCategoryId(id);
        category.setSource(&before);
        const edi_app::OptionListModel* made = held();
        category.setSource(&after);
        return made != nullptr && held() == made;
    }
};

static void registerGeneratedCategoryReader() {
    qmlRegisterType<GeneratedCategoryReader>("GeneratedCategoryReading", 1, 0,
                                             "GeneratedCategoryReader");
}
Q_COREAPP_STARTUP_FUNCTION(registerGeneratedCategoryReader)
#include "test_generated_category_read.moc"
