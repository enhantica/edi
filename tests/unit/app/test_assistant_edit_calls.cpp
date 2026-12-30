// SPDX-License-Identifier: BSD-3-Clause
// One edit call of the assistant on the LBCO example, as plain text for its Qt Quick cases.
#include "../../fixtures/projects/example_roots.hpp"

#include <QtQml/qqml.h>

#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "assistant_native_tools.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"

class AssistantEditCaller : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    // `refusal` is the message of a refused call. Otherwise the edit is applied to the project: `made` says whether
    // there was one, `before` lists the flags it reports, and `value` and `free` are those of length_a afterwards.
    Q_INVOKABLE QVariantMap call(const QString& tool, const QString& arguments) const {
        edi::Project project = edi::load_project(QUICK_TEST_SOURCE_DIR
                                                 "/../../../" EDI_TEST_FIXED_EXAMPLES_DIR "/pd-neut-cwl_lbco-hrpt/project");
        std::vector<std::pair<std::string, bool>> flags;
        QVariantMap result{{"refusal", QString()}, {"made", false}};
        try {
            const QJsonObject given = QJsonDocument::fromJson(arguments.toUtf8()).object();
            const auto edit = edi_app::assistant_native_edit(project, tool, given, flags);
            result["made"] = edit.has_value();
            if (edit) (*edit)();
        } catch (const std::exception& error) {
            result["refusal"] = QString::fromUtf8(error.what());
        }
        QStringList before;
        for (const auto& [name, free] : flags)
            before.append(QString::fromStdString(name) + (free ? " free" : " fixed"));
        result["before"] = before.join('|');
        for (const auto& entry : edi::parameter_entries(project)) {
            if (entry.path != "structure.cell.length_a") continue;
            result["value"] = entry.parameter->value.get();
            result["free"] = entry.parameter->free.get();
        }
        return result;
    }
};

static void registerAssistantEditCaller() {
    qmlRegisterType<AssistantEditCaller>("AssistantEditCalls", 1, 0, "AssistantEditCaller");
}
Q_COREAPP_STARTUP_FUNCTION(registerAssistantEditCaller)
#include "test_assistant_edit_calls.moc"
