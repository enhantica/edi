// SPDX-License-Identifier: BSD-3-Clause
#include "project_view_model.hpp"

#include <edi/model.hpp>

#include <QColor>
#include <QCoreApplication>
#include <QFont>
#include <QFontMetricsF>
#include <QMutex>
#include <QQuickItem>
#include <QQuickWindow>
#include <QScopedValueRollback>
#include <QVariant>
#include <QtQuickTemplates2/private/qquicktooltip_p.h>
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

QQuickItem* namedItem(QQuickItem* root, const QString& name) {
    if (root->objectName() == name) return root;
    for (auto* child : root->childItems()) {
        if (auto* result = namedItem(child, name)) return result;
    }
    return nullptr;
}

QString paintText(const QQuickItem* item) {
    const auto display = item->property("displayText");
    return (display.isValid() ? display : item->property("text")).toString();
}

bool wholeInk(const QQuickItem* item, const QString& text) {
    if (!item || text.isEmpty() || item->width() <= 0 || item->height() <= 0) return false;
    const auto color = item->property("color").value<QColor>();
    if (!color.isValid() || color.alpha() == 0 || item->property("truncated").toBool()) return false;
    const QFontMetricsF metrics(item->property("font").value<QFont>());
    auto ink = metrics.tightBoundingRect(text);
    if (ink.isEmpty()) return false;
    const auto left = item->property("leftPadding").toReal();
    const auto right = item->property("rightPadding").toReal();
    const auto spare = item->width() - left - right - metrics.horizontalAdvance(text);
    const auto effective = item->property("effectiveHorizontalAlignment");
    const auto alignment = (effective.isValid() ? effective : item->property("horizontalAlignment")).toInt();
    auto x = left;
    if (alignment == Qt::AlignRight) x += spare;
    if (alignment == Qt::AlignHCenter) x += spare / 2;
    ink.translate(x, item->baselineOffset());
    if (!item->boundingRect().contains(ink)) return false;
    for (auto* ancestor = item; ancestor; ancestor = ancestor->parentItem()) {
        if (!ancestor->isVisible() || ancestor->opacity() <= 0) return false;
        if (ancestor->clip() && !ancestor->boundingRect().contains(item->mapRectToItem(ancestor, ink))) {
            return false;
        }
    }
    auto* viewport = item->window()->contentItem();
    return viewport->boundingRect().contains(item->mapRectToItem(viewport, ink));
}

}  // namespace

class HiddenEditWorkProbe final : public QObject {
    Q_OBJECT
public:
    ~HiddenEditWorkProbe() override { stopFrames(); }

    Q_INVOKABLE bool available() const { return EDI_UI_INSTRUMENTATION; }

    Q_INVOKABLE void watchFrames(QQuickItem* group, ProjectViewModel* project, int bank, bool magnetic,
                                 bool afterPreview) {
        stopFrames();
        const QMutexLocker lock(&frame_lock_);
        const auto size = magnetic ? 1 : 2;
        frames_ = QVariantList(size);
        pending_ = QVariantList(size);
        publications_ = 0;
        auto* window = group->window();
        publication_ = connect(project, &ProjectViewModel::recalculated, this, [this] {
            const QMutexLocker lock(&frame_lock_);
            ++publications_;
        });
        // Qt holds the GUI thread here. Record the text and clip going into the
        // scene graph, then keep the samples only once that frame is presented.
        sync_ = connect(window, &QQuickWindow::beforeSynchronizing, this, [=, this] {
            const QMutexLocker lock(&frame_lock_);
            pending_.fill(QVariant{});
            if (bank != project->currentExperimentIndex() || (afterPreview && publications_ == 0)) return;
            const auto neighbourName = magnetic ? QStringLiteral("magneticReflections.minD.")
                                                : QStringLiteral("linkedStructure.scale.");
            const auto resultName = magnetic ? QStringLiteral("magneticReflections.count.")
                                             : QStringLiteral("linkedStructure.weightFraction.");
            for (qsizetype row = 0; row < frames_.size(); ++row) {
                if (frames_[row].isValid()) continue;
                const auto suffix = QString::number(row);
                auto* neighbour = namedItem(group, neighbourName + suffix);
                if (!neighbour || !wholeInk(neighbour, paintText(neighbour))) continue;
                auto* delegate = neighbour;
                while (delegate && !delegate->property("styledBy").isValid()) delegate = delegate->parentItem();
                auto* result = delegate ? namedItem(delegate, resultName + suffix) : nullptr;
                const auto text = result ? paintText(result) : QString{};
                auto* tooltip = result && magnetic ? qmlAttachedPropertiesObject<QQuickToolTip>(result, false) : nullptr;
                pending_[row] = QVariantMap{
                    {"text", text}, {"ink", wholeInk(result, text)},
                    {"tooltip", tooltip ? tooltip->property("text").toString() : QString{}},
                    {"error", result ? result->property("uncertainty").toString() : QString{}},
                    {"reason", result ? result->property("uncertaintyReason").toString() : QString{}},
                    {"bank", bank}, {"revision", QString::number(project->revision())},
                    {"publication", publications_}};
            }
        }, Qt::DirectConnection);
        swap_ = connect(window, &QQuickWindow::frameSwapped, this, [this] {
            const QMutexLocker lock(&frame_lock_);
            for (qsizetype row = 0; row < pending_.size(); ++row) {
                if (pending_[row].isValid() && !frames_[row].isValid()) frames_[row] = pending_[row];
            }
        }, Qt::DirectConnection);
    }

    Q_INVOKABLE QVariantList frames() const {
        const QMutexLocker lock(&frame_lock_);
        for (const auto& frame : frames_) {
            if (!frame.isValid()) return {};
        }
        return frames_;
    }

    Q_INVOKABLE bool samePublication(const QVariantMap& frame, ProjectViewModel* project) const {
        const QMutexLocker lock(&frame_lock_);
        return frame.value("bank").toInt() == project->currentExperimentIndex()
            && frame.value("revision").toString() == QString::number(project->revision())
            && frame.value("publication").toInt() == publications_;
    }

    Q_INVOKABLE void stopFrames() {
        disconnect(sync_);
        disconnect(swap_);
        disconnect(publication_);
    }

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

private:
    mutable QMutex frame_lock_;
    QMetaObject::Connection sync_, swap_, publication_;
    QVariantList frames_, pending_;
    int publications_ = 0;
};

static void registerHiddenEditWorkProbe() {
    qmlRegisterSingletonType<HiddenEditWorkProbe>("EdiHiddenEditWork", 1, 0, "EditWork",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new HiddenEditWorkProbe; });
}
Q_COREAPP_STARTUP_FUNCTION(registerHiddenEditWorkProbe)

}  // namespace edi_app

#include "test_hidden_edit_work_probe.moc"
