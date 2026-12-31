// SPDX-License-Identifier: BSD-3-Clause
#include <algorithm>
#include <memory>
#include <utility>
#include <type_traits>

#include <QHash>
#include <QPointer>
#include <QQuickItem>
#include <QQmlEngine>
#include <QSet>
#include <QVariantMap>
#include <QtQml/qqml.h>

#include "experiment_view_model.hpp"
#include "parameter_item.hpp"
#include "parameter_table_model.hpp"
#include "pattern_model.hpp"
#include "project_view_model.hpp"
#include "structure_view_model.hpp"

namespace edi_app {
namespace {

struct Reads {
    explicit Reads(int rows) : rows(rows) {}

    void read(int row) {
        if (row >= 0) ++calls[row];
    }

    QHash<int, int> calls;
    int rows;
    QString unrelated;
    int unrelatedCalls = 0;
};

template <typename Model>
class CountedRows final : public Model {
public:
    template <typename... Args>
    explicit CountedRows(const std::shared_ptr<Reads>& reads, Args&&... args)
        : Model(std::forward<Args>(args)...), reads_(reads) {}

    QVariant role(int row, const QString& name) const { return Model::get(row, name); }

    void keepRows(int count) {
        auto rows = Model::tableRows().sliced(0, std::min(qsizetype(count), Model::tableRows().size()));
        // Put the authored first block's length a out of view. The remaining rows retain their native items.
        if (rows.size() > 1) rows.move(0, rows.size() / 2);
        Model::setTableRows(rows);
    }

protected:
    QVariant roleValue(int row, int column) const override {
        reads_->read(row);
        if constexpr (std::is_same_v<Model, ParameterTableModel>) {
            if (!reads_->unrelated.isEmpty()) {
                const auto* item = qobject_cast<const ParameterItem*>(
                    Model::tableRows().at(row).values.front().template value<QObject*>());
                if (item && item->fullName() == reads_->unrelated) ++reads_->unrelatedCalls;
            }
        }
        return Model::roleValue(row, column);
    }

private:
    std::shared_ptr<Reads> reads_;
};

class CountedPattern final : public PatternModel {
public:
    CountedPattern(const std::shared_ptr<Reads>& reads, const edi::ExperimentBase& experiment, QObject* parent)
        : PatternModel(experiment, parent), reads_(reads) {}

    int rowCount(const QModelIndex& parent = {}) const override {
        return std::min(PatternModel::rowCount(parent), reads_->rows);
    }

    QVariant data(const QModelIndex& index, int role) const override {
        if (!index.isValid()) return {};
        reads_->read(index.row());
        return PatternModel::data(index, role);
    }

private:
    std::shared_ptr<Reads> reads_;
};

// A measuring delegate is complete before the app parents it to the measuring host. Count its
// cell shells there, synchronously, including delegates made and released between frames.
int cellCount(const QQuickItem* parent) {
    const auto children = parent->childItems();
    int cells = 0;
    for (const auto* child : children)
        if (child->property("horizontalAlignment").isValid()) ++cells;
    if (cells > 1) return cells;
    for (const auto* child : children)
        if (const int count = cellCount(child); count > 0) return count;
    return 0;
}

}  // namespace

class TableWorkProbe final : public QObject {
    Q_OBJECT

public:
    Q_INVOKABLE bool install(ProjectViewModel* project, const QString& kind, int size,
                             StructureViewModel* structure, ExperimentViewModel* experiment) {
        disconnect(measuring_);
        reads_ = std::make_shared<Reads>(size);
        if (kind == "atoms") {
            if (!structure) return false;
            auto* model = new CountedRows<AtomSiteListModel>(reads_, structure->structure_, structure->editor_,
                                                             *project->registry_, structure);
            model_ = model;
            structure->atom_sites_ = model;
            return model->count() == size;
        }
        if (kind == "datasets") {
            auto* model = new CountedRows<ExperimentListModel>(reads_, project);
            model->setColumns({QStringLiteral("Temperature")});
            model->setDatasets(experiment, size, [size](int row) {
                ExperimentListModel::Dataset data;
                data.name = QStringLiteral("run_%1").arg(row + 1);
                data.file = data.name + QStringLiteral(".xy");
                data.extracted = {row == size / 2 ? QStringLiteral("0.000123456 K") : QStringLiteral("3.125 K")};
                return data;
            });
            model_ = model;
            project->dataset_list_ = model;
            return model->count() == size;
        }
        if (kind == "measured") {
            if (!experiment) return false;
            auto* model = new CountedPattern(reads_, *experiment->experiment(), experiment);
            model_ = model;
            experiment->pattern_ = model;
            return model->rowCount() == size;
        }
        if (kind != "parameters") return false;
        auto* model = new CountedRows<ParameterTableModel>(reads_, *project->registry_, project);
        model->sync();
        model->keepRows(size);
        model_ = model;
        project->parameters_ = model;
        // A site's occupancy is independent of the two cell lengths and stays offscreen
        // even if the table restores its usual ordering after the edit.
        for (int row = 12; row < model->count() && reads_->unrelated.isEmpty(); ++row) {
            const auto* item = qobject_cast<const ParameterItem*>(model->role(row, QStringLiteral("parameter")).value<QObject*>());
            if (item && item->category() == QStringLiteral("atom_site") && item->name() == QStringLiteral("occupancy"))
                reads_->unrelated = item->fullName();
        }
        if (reads_->unrelated.isEmpty()) return false;
        return model->count() == size;
    }

    Q_INVOKABLE bool owns(QObject* model) const { return model && model_ == model; }

    Q_INVOKABLE void watchMeasurement(QQuickItem* host) {
        disconnect(measuring_);
        attached_.clear();
        if (!host) return;
        measuring_ = connect(host, &QQuickItem::childrenChanged, this, [this, host] {
            QSet<const QQuickItem*> attached;
            for (const auto* row : host->childItems()) {
                attached.insert(row);
                if (attached_.contains(row)) continue;
                if (const int count = cellCount(row); count > 0) {
                    ++measured_rows_;
                    measured_cells_ += count;
                }
            }
            attached_ = std::move(attached);
        });
    }

    Q_INVOKABLE void begin() {
        reads_->calls.clear();
        reads_->unrelatedCalls = 0;
        measured_rows_ = 0;
        measured_cells_ = 0;
    }

    Q_INVOKABLE QVariantMap snapshot(int visibleRows) const {
        int hiddenCalls = 0, hiddenRows = 0;
        for (auto read = reads_->calls.cbegin(); read != reads_->calls.cend(); ++read) {
            const int row = read.key();
            const int count = read.value();
            if (row >= visibleRows && count > 0) {
                hiddenCalls += count;
                ++hiddenRows;
            }
        }
        return {{QStringLiteral("hiddenCalls"), hiddenCalls}, {QStringLiteral("hiddenRows"), hiddenRows},
                {QStringLiteral("unrelated"), reads_->unrelated},
                {QStringLiteral("unrelatedCalls"), reads_->unrelatedCalls},
                {QStringLiteral("measuredRows"), measured_rows_}, {QStringLiteral("measuredCells"), measured_cells_}};
    }

    Q_INVOKABLE bool pendingWork(QQuickItem* table) const {
        return std::ranges::any_of(table->children(), [](const QObject* child) {
            return child->inherits("QQmlTimer") && !child->property("repeat").toBool() &&
                   child->property("running").toBool();
        });
    }

private:
    std::shared_ptr<Reads> reads_;
    QPointer<QObject> model_;
    QMetaObject::Connection measuring_;
    QSet<const QQuickItem*> attached_;
    int measured_rows_ = 0;
    int measured_cells_ = 0;
};

}  // namespace edi_app

static void registerTableWorkProbe() {
    qmlRegisterSingletonType<edi_app::TableWorkProbe>("EdiTableWork", 1, 0, "Work",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new edi_app::TableWorkProbe; });
}
Q_COREAPP_STARTUP_FUNCTION(registerTableWorkProbe)

#include "test_table_work_probe.moc"
