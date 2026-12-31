// SPDX-License-Identifier: BSD-3-Clause
#include "project_view_model.hpp"

#include <edi/model.hpp>

#include <QCoreApplication>
#include <QMutex>
#include <QScopedValueRollback>
#include <QVariant>
#include <QtQml/qqml.h>
#include <chrono>
#include <memory>
#include <semaphore>

namespace edi_app {
namespace {

QMutex observation_lock;
QVariantList calls;
thread_local bool reading_reference = false;

#if EDI_UI_INSTRUMENTATION
void observe(edi::detail::DerivedWork work, std::string_view bank, std::string_view phase) {
    if (reading_reference) return;
    const QMutexLocker lock(&observation_lock);
    calls.append(QVariantMap{{"kind", work == edi::detail::DerivedWork::WeightFractions ? QStringLiteral("fraction")
                                                                                     : QStringLiteral("magnetic")},
                             {"bank", QString::fromUtf8(bank.data(), static_cast<qsizetype>(bank.size()))},
                             {"phase", QString::fromUtf8(phase.data(), static_cast<qsizetype>(phase.size()))}});
}
#endif

}  // namespace

class HiddenEditWorkProbe final : public QObject {
    Q_OBJECT
public:
    Q_INVOKABLE bool available() const { return EDI_UI_INSTRUMENTATION; }

    Q_INVOKABLE void begin() {
        const QMutexLocker lock(&observation_lock);
        calls.clear();
#if EDI_UI_INSTRUMENTATION
        edi::detail::set_derived_work_observer(observe);
#endif
    }

    Q_INVOKABLE void stop() {
#if EDI_UI_INSTRUMENTATION
        edi::detail::set_derived_work_observer(nullptr);
#endif
    }

    Q_INVOKABLE QVariantList observed() const {
        const QMutexLocker lock(&observation_lock);
        return calls;
    }

    // The marker runs after the old preview. Do not pump GUI events while it runs, so the
    // test can commit another edit with the old result already queued for delivery.
    Q_INVOKABLE bool previewIsQueued(ProjectViewModel* project) const {
#if EDI_WORKER_OWNER_THREAD
        Q_UNUSED(project);
        return false;
#else
        if (!project || !project->calculating()) return false;
        const auto done = std::make_shared<std::binary_semaphore>(0);
        project->assistantWorker().submit("preview delivery witness", [done](const auto&, const auto&) {
            done->release();
            return edi::work::Delivery{};
        });
        return done->try_acquire_for(std::chrono::seconds(12));
#endif
    }

    // A regression pin for the same published model. A scratch reopen may calculate
    // another state. This explicit reader is outside the observation of app work.
    Q_INVOKABLE QVariantMap magneticReference(ProjectViewModel* project) const {
        if (!project || project->currentExperimentIndex() < 0) return {};
        const QScopedValueRollback reference(reading_reference, true);
        const auto& bank = project->project().experiments[project->currentExperimentIndex()];
        for (const auto& link : bank->linked_structures) {
            if (!edi::takes_magnetic_d_limit(*link)) continue;
            const auto result = edi::magnetic_reflection_count(*link);
            if (result) return {{"kept", QString::number(static_cast<qulonglong>(result->kept))},
                                {"all", QString::number(static_cast<qulonglong>(result->all))}};
        }
        return {};
    }
};

static void registerHiddenEditWorkProbe() {
    qmlRegisterSingletonType<HiddenEditWorkProbe>("EdiHiddenEditWork", 1, 0, "EditWork",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new HiddenEditWorkProbe; });
}
Q_COREAPP_STARTUP_FUNCTION(registerHiddenEditWorkProbe)

}  // namespace edi_app

#include "test_hidden_edit_work_probe.moc"
