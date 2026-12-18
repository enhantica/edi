// SPDX-License-Identifier: BSD-3-Clause
// TestProject (QML singleton, import edi.app.test): what the open project would save, read from its native model. A scan
// shows one dataset's fitted values in place of the template's, so the view model's lists cannot tell the two apart.
#include <QCoreApplication>
#include <QQmlEngine>
#include <QVariantMap>

#include "edi/background_estimate.hpp"
#include "project_view_model.hpp"

namespace {

class TestProject : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    // The saved background of the first experiment: `mode` ("auto" or "manual") and `points`, the [position, intensity]
    // pairs in their order. Empty without an experiment.
    Q_INVOKABLE QVariantMap savedBackground(const edi_app::ProjectViewModel* project) const {
        if (project == nullptr || project->savedModel().experiments.empty()) return {};
        const edi::ExperimentBase& experiment = *project->savedModel().experiments.front();
        QVariantList points;
        for (const auto& point : experiment.background) {
            points.append(QVariant(QVariantList{point->position.get(), point->intensity.value.get()}));
        }
        return {{QStringLiteral("mode"), QString::fromStdString(edi::background_estimate_mode(experiment))},
                {QStringLiteral("points"), points}};
    }
};

void register_test_project() {
    qmlRegisterSingletonType<TestProject>("edi.app.test", 1, 0, "TestProject",
                                          [](QQmlEngine*, QJSEngine*) -> QObject* { return new TestProject; });
}
Q_COREAPP_STARTUP_FUNCTION(register_test_project)

}  // namespace

#include "test_project.moc"
