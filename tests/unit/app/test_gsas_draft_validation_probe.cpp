// SPDX-License-Identifier: BSD-3-Clause
#include <QCoreApplication>
#include <QVariantMap>
#include <QtQml/qqml.h>

#include "project_view_model.hpp"

namespace {
class DraftValidationProbe final : public QObject {
    Q_OBJECT

   public:
    Q_INVOKABLE QVariantMap snapshot(QObject* project) const {
        const auto* model = qobject_cast<const edi_app::ProjectViewModel*>(project);
        if (!model) return {};
        const auto work = model->draftChecks();
        return {
            {"patterns", static_cast<qulonglong>(work.patterns)},
            {"projectCopies", static_cast<qulonglong>(work.project_copies)},
        };
    }
};

void registerDraftValidationProbe() {
    qmlRegisterSingletonType<DraftValidationProbe>(
        "GsasDraftValidation", 1, 0, "DraftValidationProbe",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new DraftValidationProbe; });
}
}  // namespace

Q_COREAPP_STARTUP_FUNCTION(registerDraftValidationProbe)
#include "test_gsas_draft_validation_probe.moc"
