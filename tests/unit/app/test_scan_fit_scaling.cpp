// SPDX-License-Identifier: BSD-3-Clause
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QScopeGuard>
#include <QVariantMap>
#include <QtQml/qqml.h>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <utility>

#include "edi/fit_job.hpp"
#include "edi/io.hpp"
#include "fit_view_model.hpp"
#include "project_view_model.hpp"

namespace {
using namespace std::chrono_literals;

// Stop at the next file's start, after the current file's result has been posted.
class ScanPacer {
   public:
    ScanPacer() {
        active_.store(this);
        edi::set_scan_file_start_observer([](const auto&, const auto&) {
            if (auto* pacer = active_.load()) pacer->atFileStart();
        });
    }

    ~ScanPacer() {
        edi::set_scan_file_start_observer(nullptr);
        active_.store(nullptr);
    }

    bool deliverThrough(int fitted) {
        std::unique_lock lock(mutex_);
        admitted_ = fitted;
        changed_.notify_all();
        return changed_.wait_for(lock, 2s, [this, fitted] { return started_ > fitted; });
    }

    void release() {
        const std::lock_guard lock(mutex_);
        released_ = true;
        changed_.notify_all();
    }

   private:
    void atFileStart() {
        std::unique_lock lock(mutex_);
        ++started_;
        changed_.notify_all();
        changed_.wait(lock, [this] { return released_ || started_ <= admitted_; });
    }

    static inline std::atomic<ScanPacer*> active_{nullptr};
    std::mutex mutex_;
    std::condition_variable changed_;
    int admitted_ = 0;
    int started_ = 0;
    bool released_ = false;
};

class OwnerWork : public QObject {
   public:
    int queued = 0;
    int rows = 0;

   private:
    bool eventFilter(QObject*, QEvent* event) override {
        if (event->type() == QEvent::MetaCall) ++queued;
        return false;
    }
};

class ScanFitScaling : public QObject {
    Q_OBJECT

   public:
    Q_INVOKABLE QVariantMap measure(int files) {
        constexpr int paced = 4;
        constexpr int burst = 24;
        const QDir root(qEnvironmentVariable("EDI_SCAN_SCALING_PROJECTS"));
        ScanPacer pacer;
        auto model = edi::load_project(root.filePath(QString::number(files)).toStdString(),
                                       edi::ProjectLoadMode::Construction);
        edi_app::ProjectViewModel project(std::move(model), nullptr);
        auto* fit = project.fit();
        auto* datasets = project.datasets();
        if (datasets->count() != files || !fit->available()) {
            return {{"error", "The synthetic project must list every file and allow a sequential fit"}};
        }
        fit->start();
        const auto finish = qScopeGuard([&] {
            if (fit->nativeRunning()) fit->cancel();
            pacer.release();
        });
        fit->setFollowing(false);
        if (!fit->nativeRunning() || !pacer.deliverThrough(0)) {
            return {{"error", "The real fit worker must reach the first synthetic file"}};
        }
        auto drain = [&project] {
            QCoreApplication::sendPostedEvents(&project, QEvent::MetaCall);
            QCoreApplication::sendPostedEvents(&project, QEvent::MetaCall);
        };
        drain();
        OwnerWork work;
        project.installEventFilter(&work);
        connect(datasets, &QAbstractItemModel::dataChanged, &work,
                [&](const QModelIndex& first, const QModelIndex& last) {
                    work.rows += last.row() - first.row() + 1;
                });
        connect(datasets, &QAbstractItemModel::modelReset, &work, [&] { work.rows += datasets->count(); });
        for (int result = 1; result <= paced; ++result) {
            if (!pacer.deliverThrough(result)) {
                return {{"error", "The worker must post each paced fit result"}};
            }
            drain();
            if (fit->scanFitted() != result || project.experimentGroups()->get(0, "fittedCount").toInt() != result ||
                !datasets->get(result - 1, "fitted").toBool()) {
                return {{"error", "Each paced result must reach progress, the group count and its dataset row"},
                        {"result", result}, {"progress", fit->scanFitted()},
                        {"group", project.experimentGroups()->get(0, "fittedCount")}};
            }
        }
        const int pacedRows = work.rows;
        work.queued = 0;
        work.rows = 0;
        if (!pacer.deliverThrough(paced + burst)) {
            return {{"error", "The worker must complete the burst while the owner is parked"}};
        }
        drain();
        int fittedRows = 0;
        for (int row = 0; row < paced + burst; ++row) {
            if (datasets->get(row, "fitted").toBool()) ++fittedRows;
        }
        return {{"pacedRows", pacedRows}, {"burstRows", work.rows}, {"queued", work.queued}, {"burst", burst},
                {"expected", paced + burst}, {"progress", fit->scanFitted()},
                {"nextFitted", datasets->get(paced + burst, "fitted").toBool()}, {"fittedRows", fittedRows},
                {"group", project.experimentGroups()->get(0, "fittedCount")}};
    }
};

void registerScanFitScaling() {
    qmlRegisterSingletonType<ScanFitScaling>("EdiScanFitScaling", 1, 0, "ScanFitScaling",
                                              [](QQmlEngine*, QJSEngine*) -> QObject* { return new ScanFitScaling; });
}
}  // namespace

Q_COREAPP_STARTUP_FUNCTION(registerScanFitScaling)
#include "test_scan_fit_scaling.moc"
