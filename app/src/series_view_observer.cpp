// SPDX-License-Identifier: BSD-3-Clause
#include "series_view_observer.hpp"

#if EDI_UI_INSTRUMENTATION
#include <QAbstractItemModel>
#include <QCryptographicHash>
#include <QDataStream>
#include <QIODevice>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonObject>
#include <QMetaType>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickWindow>
#include <QSet>
#include <QVariant>
#include <algorithm>
#include <cstdio>
#include <utility>

#include "evolution_view_model.hpp"
#include "experiment_view_model.hpp"
#include "fit_view_model.hpp"
#include "item_locator.hpp"
#include "measured_layer.hpp"
#include "pattern_chart_controller.hpp"
#include "project_view_model.hpp"
#include "report_view_model.hpp"
#include "scan_layer.hpp"
#include "scan_session.hpp"
#include "structure_view_controller.hpp"
#include "ui_probe.hpp"

namespace edi_app {
namespace {

struct Location {
    QString page;
    QString tab;
    QString sidebar_tab;
    bool reachable = false;
};

struct ViewKind {
    const char* type;
    const char* kind;
};

const ViewKind* viewKind(const QQuickItem& item) {
    static constexpr ViewKind kinds[]{
        {"PatternChart", "V1"}, {"MeasCalcChart", "V2"}, {"SingleCrystalChart", "V3"}, {"ScanViewChart", "V4"},
        {"CorrelationChart", "V5"}, {"EvolutionChart", "V6"}, {"StructureView", "V7"}, {"DataTable", "V8"},
        {"ParametersGroup", "V9"}, {"ExperimentsGroup", "V10"}, {"MeasuredRangeGroup", "V11"},
        {"ReportPreview", "V12"}, {"ReportTable", "V13"}, {"Assistant", "V16"}};
    for (const QMetaObject* meta = item.metaObject(); meta; meta = meta->superClass()) {
        const QString name = QString::fromLatin1(meta->className()).section(QLatin1String("_QML"), 0, 0);
        for (const ViewKind& kind : kinds) {
            if (name == QLatin1String(kind.type)) return &kind;
        }
    }
    return nullptr;
}

QString firstViewName(const QQuickItem& item) {
    if (item.objectName() == QLatin1String("report.preview")) return QStringLiteral("V12/report");
    if (const auto* kind = viewKind(item); kind && QLatin1String(kind->type) == QLatin1String("PatternChart")) {
        if (const auto* controller = item.findChild<PatternChartController*>()) return controller->traceViewId();
    }
    if (item.objectName() != QLatin1String("evolution")) return {};
    for (const auto* parent = item.parentItem(); parent; parent = parent->parentItem()) {
        const QString name = parent->property("pageName").toString();
        if (!name.isEmpty()) return name == QLatin1String("analysis") ? QStringLiteral("evolution") : QString();
    }
    return {};
}

QQuickItem* quickProperty(const QObject& object, const char* property) {
    return object.property(property).value<QQuickItem*>();
}

QAbstractItemModel* displayedModel(const QQuickItem& item) {
    const QVariant model = item.property("model");
    if (model.metaType() == QMetaType::fromType<QJSValue>())
        return qobject_cast<QAbstractItemModel*>(model.value<QJSValue>().toQObject());
    return model.value<QAbstractItemModel*>();
}

// What a table shows its rows from: its own source model when it holds one (a mirror between them holds changes while
// the table is hidden, so the source is the input and the mirror's changes are the table's refreshes).
QAbstractItemModel* inputModel(const QQuickItem& item) {
    const QVariant source = item.property("sourceModel");
    QObject* object = source.metaType() == QMetaType::fromType<QJSValue>() ? source.value<QJSValue>().toQObject()
                                                                           : source.value<QObject*>();
    if (auto* model = qobject_cast<QAbstractItemModel*>(object)) return model;
    return displayedModel(item);
}

// The item whose `model` a table view's rows are drawn from: the table itself, or a report table's list.
QQuickItem* modelHolder(QQuickItem& item, const QString& type) {
    if (type != QLatin1String("ReportTable")) return &item;
    for (auto* child : item.findChildren<QQuickItem*>()) {
        if (child->inherits("QQuickListView")) return child;
    }
    return nullptr;
}

QVariant boundValue(const QObject& object, const char* property) {
    QVariant value = object.property(property);
    if (value.metaType() == QMetaType::fromType<QJSValue>()) return value.value<QJSValue>().toVariant();
    return value;
}

QObject* boundObject(const QObject& object, const char* property) {
    const QVariant value = object.property(property);
    if (value.metaType() == QMetaType::fromType<QJSValue>()) return value.value<QJSValue>().toQObject();
    return value.value<QObject*>();
}

// The report whose table `item` is, its own or its preview's.
const ReportViewModel* reportOf(const QQuickItem& item) {
    for (const auto* at = &item; at; at = at->parentItem()) {
        if (const auto* model = qobject_cast<ReportViewModel*>(boundObject(*at, "report"))) return model;
    }
    return nullptr;
}

void addTabRoots(QHash<const QQuickItem*, Location>& locations, const QString& page,
                 const QQmlListReference& buttons, const QQmlListReference& items, QQuickItem* swipe) {
    if (!buttons.canCount() || !buttons.canAt()) return;
    for (int index = 0; index < buttons.count(); ++index) {
        const QObject* button = buttons.at(index);
        if (!button) continue;
        // Join the observer's tab identity to the QML control, independent of the displayed label.
        constexpr QLatin1StringView tabSeparator(".tab.");
        const QString name = button->objectName();
        const auto separator = name.indexOf(tabSeparator);
        if (separator < 0 || separator + tabSeparator.size() == name.size()) continue;
        const QString key = name.sliced(separator + tabSeparator.size()).toLower();
        auto* item = items.canCount() && items.canAt() && index < items.count()
                         ? qobject_cast<QQuickItem*>(items.at(index))
                         : nullptr;
        if (!item && swipe) {
            if (!QMetaObject::invokeMethod(swipe, "itemAt", Qt::DirectConnection,
                                           Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, index))) continue;
        }
        if (!item) continue;
        const auto* control = qobject_cast<const QQuickItem*>(button);
        locations.insert(item, {page, key, {}, control && control->isVisible()});
    }
}

QHash<const QQuickItem*, Location> tabLocations(QQuickWindow& window,
                                               const QList<QPointer<QQuickItem>>& page_buttons) {
    QHash<const QQuickItem*, Location> locations;
    for (const char* name : {"workflow.home.mainContent", "workflow.home.sidebarHost"}) {
        if (const auto* home = findNamedItemUnder(window.contentItem(), QString::fromLatin1(name)))
            locations.insert(home, {QStringLiteral("home"), QStringLiteral("page"), {}, true});
    }
    for (const auto& button : page_buttons) {
        if (!button) continue;
        const auto* loader = quickProperty(*button, "page");
        auto* page = loader ? quickProperty(*loader, "item") : nullptr;
        if (!page) continue;
        const QString name = page->property("pageName").toString();
        if (name.isEmpty()) continue;
        locations.insert(page, {name, {}, {}, false});
        if (auto* main = quickProperty(*page, "pageViewItem")) {
            addTabRoots(locations, name, QQmlListReference(main, "tabs"), {},
                        quickProperty(*main, "pagesView"));
        } else {
            addTabRoots(locations, name, QQmlListReference(page, "mainTabs"), QQmlListReference(page, "mainItems"),
                        quickProperty(*page, "defaultMainPages"));
        }
    }
    return locations;
}

bool shownProperty(const QQuickItem& item, const char* name) {
    const QVariant value = item.property(name);
    return value.metaType().id() != QMetaType::Bool || value.toBool();
}

QJsonArray shownChain(const QQuickItem& item) {
    QJsonArray chain;
    for (const auto* ancestor = &item; ancestor; ancestor = ancestor->parentItem()) {
        const bool shown = ancestor == &item ? isItemShown(ancestor) : ancestor->isVisible() && ancestor->opacity() > 0;
        chain.append(shown && shownProperty(*ancestor, "current") && shownProperty(*ancestor, "shown"));
    }
    return chain;
}

bool allShown(const QJsonArray& chain) {
    return !chain.isEmpty() && std::all_of(chain.cbegin(), chain.cend(), [](const auto& value) {
        return value.toBool();
    });
}

bool reachableView(const QQuickItem& item, const Location& location, const QString& type) {
    if (!location.reachable) return false;
    // A view drawn inside a single-crystal chart (its pattern on the axis) is reached only through that chart.
    for (const QQuickItem* ancestor = item.parentItem(); ancestor; ancestor = ancestor->parentItem()) {
        const ViewKind* kind = viewKind(*ancestor);
        if (kind && QLatin1String(kind->type) == QLatin1String("SingleCrystalChart"))
            return reachableView(*ancestor, location, QLatin1String(kind->type));
    }
    if (type == QLatin1String("SingleCrystalChart"))
        return item.property("reportMode").toBool() || item.property("stacked").toBool() ||
               boundObject(item, "experiment") != nullptr;
    if (type == QLatin1String("MeasCalcChart")) return boundObject(item, "experiment") != nullptr;
    return true;
}

void addColumn(QCryptographicHash& digest, const edi::PatternSource::Column& column) {
    const qsizetype size = column ? static_cast<qsizetype>(column->size()) : -1;
    digest.addData(QByteArrayView(reinterpret_cast<const char*>(&size), sizeof(size)));
    if (size > 0) {
        digest.addData(QByteArrayView(reinterpret_cast<const char*>(column->data()),
                                      size * static_cast<qsizetype>(sizeof(double))));
    }
}

QByteArray experimentInput(const ExperimentViewModel& experiment) {
    QCryptographicHash digest(QCryptographicHash::Sha256);
    const auto& pattern = experiment.patternSource();
    for (const auto* column : {&pattern.x, &pattern.meas, &pattern.su, &pattern.calc.samples(), &pattern.bkg,
                               &pattern.resid, &pattern.refln_calc}) addColumn(digest, *column);
    for (const auto& phase : pattern.phases) addColumn(digest, phase.position);
    for (const auto& component : pattern.components) addColumn(digest, component.net);
    return digest.result();
}

QByteArray tableInput(const QAbstractItemModel& model) {
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    auto roles = model.roleNames().keys();
    std::sort(roles.begin(), roles.end());
    if (roles.isEmpty()) roles.append(Qt::DisplayRole);
    const int rows = model.rowCount();
    const int columns = model.columnCount();
    out << rows << columns << roles;
    for (int row = 0; row < rows; ++row) {
        for (int column = 0; column < columns; ++column) {
            const QModelIndex cell = model.index(row, column);
            for (int role : roles) {
                const QVariant value = model.data(cell, role);
                // Native objects are handles, not cell values. Their scalar roles are read independently.
                if (value.metaType().id() < QMetaType::User && !value.metaType().flags().testFlag(QMetaType::PointerToQObject))
                    out << value;
            }
        }
    }
    return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
}

class SeriesInputs {
   public:
    SeriesInputs(const ProjectViewModel* project, QByteArray index_digest)
        : project_(project), index_digest_(std::move(index_digest)) {}

    QString digest(QQuickItem& item, const QString& type) {
        QByteArray bytes;
        QDataStream out(&bytes, QIODevice::WriteOnly);
        out << type;
        if (type == QLatin1String("PatternChart") || type == QLatin1String("MeasCalcChart") ||
            type == QLatin1String("SingleCrystalChart")) {
            const auto* controller = type == QLatin1String("PatternChart") ? item.findChild<PatternChartController*>() : nullptr;
            const auto* experiment = controller ? controller->experiment() :
                qobject_cast<ExperimentViewModel*>(boundObject(item, "experiment"));
            out << (experiment ? experimentDigest(*experiment) : QByteArray());
            if (const auto* report = qobject_cast<ReportViewModel*>(boundObject(item, "report"))) {
                addReportInput(out, *report);
                out << item.property("reportExperiment").toString();
            }
            if (type == QLatin1String("SingleCrystalChart")) {
                const QQmlListReference stacked(&item, "stackedExperiments");
                if (stacked.canAt() && stacked.canCount()) {
                    for (qsizetype i = 0; i < stacked.count(); ++i) {
                        if (const auto* bank = qobject_cast<ExperimentViewModel*>(stacked.at(i))) out << experimentDigest(*bank);
                    }
                }
                out << boundValue(item, "reportData");
            }
        } else if (type == QLatin1String("StructureView")) {
            const auto* controller = item.property("controller").value<StructureViewController*>();
            const auto* structure = controller ? controller->structure() : nullptr;
            out << (structure ? QString::fromStdString(structure->sceneSource().structure_id) : QString());
            out << (structure ? structure->traceSceneRevision() : 0);
            if (controller && controller->report()) addReportInput(out, *controller->report());
        } else if (type == QLatin1String("ScanViewChart")) {
            const auto* project = qobject_cast<ProjectViewModel*>(boundObject(item, "project"));
            out << item.property("mode").toString();
            if (project && project->scanSession()) {
                if (scan_listing_.isNull())
                    scan_listing_ = ScanViewModel::traceSource(project->scanSession()->datasets()).value("data").toString();
                out << scan_listing_;
            }
        } else if (type == QLatin1String("CorrelationChart")) {
            const auto* model = qobject_cast<CorrelationViewModel*>(boundObject(item, "correlations"));
            if (model) out << model->traceAcceptedPayload().value("digest").toString();
        } else if (type == QLatin1String("EvolutionChart")) {
            const auto* model = qobject_cast<EvolutionViewModel*>(boundObject(item, "evolution"));
            if (model && project_ && model == project_->evolution()) {
                // This fit interval changes the results index on which the view's active parameter depends.
                // Use the same input identity as the native index invalidation and data-change receipts.
                return QString::fromLatin1(index_digest_.toHex());
            } else {
                out << boundValue(item, "reportSeries");
            }
        } else if (type == QLatin1String("ReportPreview")) {
            if (const auto* model = qobject_cast<ReportViewModel*>(boundObject(item, "report"))) addReportInput(out, *model);
        } else if (type == QLatin1String("ReportTable")) {
            // Its rows are the report's, made only once the page shows; what they are made from is the input.
            if (const auto* model = reportOf(item)) {
                addReportInput(out, *model);
            } else {
                out << boundValue(item, "columns") << boundValue(item, "rows") << item.property("rowsKey").toString()
                    << item.property("storedRows").toInt();
            }
        } else if (type == QLatin1String("DataTable")) {
            out << tableDigest(item);
        } else if (type == QLatin1String("ParametersGroup") || type == QLatin1String("ExperimentsGroup") ||
                   type == QLatin1String("MeasuredRangeGroup")) {
            for (auto* table : item.findChildren<QQuickItem*>()) {
                const auto* kind = viewKind(*table);
                if (kind && QLatin1String(kind->type) == QLatin1String("DataTable")) out << tableDigest(*table);
            }
            if (const auto* range = boundObject(item, "range")) {
                for (const char* property : {"minimum", "maximum", "step", "points"}) out << range->property(property);
            }
        } else {
            return {};
        }
        return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
    }

   private:
    QByteArray experimentDigest(const ExperimentViewModel& experiment) {
        auto it = experiments_.constFind(&experiment);
        if (it != experiments_.constEnd()) return it.value();
        return experiments_.insert(&experiment, experimentInput(experiment)).value();
    }

    QByteArray tableDigest(const QQuickItem& table) {
        auto* model = inputModel(table);
        if (!model) {
            QByteArray bytes;
            QDataStream out(&bytes, QIODevice::WriteOnly);
            out << boundValue(table, "sourceModel");
            return QCryptographicHash::hash(bytes, QCryptographicHash::Sha256);
        }
        auto it = tables_.constFind(model);
        if (it != tables_.constEnd()) return it.value();
        return tables_.insert(model, tableInput(*model)).value();
    }

    void addReportInput(QDataStream& out, const ReportViewModel& model) const {
        if (project_ && project_->report() == &model) out << project_->revision() << index_digest_;
    }

    const ProjectViewModel* project_;
    QByteArray index_digest_;
    QHash<const ExperimentViewModel*, QByteArray> experiments_;
    QHash<const QAbstractItemModel*, QByteArray> tables_;
    QString scan_listing_;
};

QJsonObject snapshotCounters(const QQuickItem& item, const QString& kind) {
    if (kind == QLatin1String("PatternChart")) {
        const auto* controller = item.findChild<PatternChartController*>();
        if (!controller) return {};
        QJsonObject counters{{"refreshes", controller->revision()}, {"uploads", controller->traceGeneration()}};
        if (controller->experiment()) counters.insert("generation", controller->traceSourceGeneration());
        return counters;
    }
    if (kind == QLatin1String("StructureView")) {
        const auto* controller = item.property("controller").value<StructureViewController*>();
        if (!controller) return {};
        // Each presentation repacks the instance tables in the same step, so it is also the upload.
        return {{"refreshes", controller->revision()}, {"uploads", controller->revision()}};
    }
    if (kind == QLatin1String("CorrelationChart")) {
        const int refreshes = item.property("refreshes").toInt();
        return {{"refreshes", refreshes}, {"uploads", refreshes}};
    }
    if (kind == QLatin1String("ScanViewChart")) {
        const auto* layer = item.findChild<ScanLayer*>();
        if (!layer) return {};
        return {{"refreshes", layer->traceCompletedBuilds()}, {"uploads", layer->traceUploads()}};
    }
    if (kind == QLatin1String("MeasCalcChart") || kind == QLatin1String("SingleCrystalChart") ||
        kind == QLatin1String("EvolutionChart")) {
        const auto layers = item.findChildren<MeasuredLayer*>();
        if (layers.isEmpty()) return {};
        qint64 refreshes = 0, uploads = 0;
        for (const auto* layer : layers) {
            refreshes += layer->revision();
            uploads += layer->traceUploads();
        }
        QJsonObject counters{{"refreshes", refreshes}, {"uploads", uploads}};
        if (layers.size() == 1) counters.insert("generation", layers.first()->traceUploadedRevision());
        return counters;
    }
    if (kind == QLatin1String("ReportPreview")) {
        const auto* model = item.property("report").value<ReportViewModel*>();
        if (!model) return {};
        return {{"refreshes", model->traceCompletedRefreshes()}, {"generation", model->traceViewState().value("generation")}};
    }
    // A row-change signal can invalidate a table's presentation without rebuilding or uploading it.
    // A view whose work has no native counter is still in the snapshot; leave its missing readings explicit.
    return {};
}

void writeRange(const QString& view, const char* operation, int first, int last, int rows) {
    if (first < 0 || last < first || last >= rows) return;
    EDI_UI_TRACE("model-change", {{"view", view}, {"operation", QString::fromLatin1(operation)},
                                 {"first", first}, {"last", last}, {"rows", rows}, {"incremental", true},
                                 {"changed_range", QJsonArray{first, last}}});
}

std::optional<quint64> indexedRowDigest(const edi::ScanResultIndex::Row& row) {
    return row.offset < 0 ? std::nullopt : std::optional<quint64>{row.digest};
}

}  // namespace

SeriesViewObserver::SeriesViewObserver(QQuickWindow& window, QObject* parent) : QObject(parent), window_(window) {}

SeriesViewObserver::View& SeriesViewObserver::viewFor(QQuickItem& item) {
    auto it = views_.find(&item);
    if (it != views_.end()) return it.value();
    QString id = firstViewName(item);
    if (id.isEmpty() || named_views_.contains(id)) id = QStringLiteral("view-%1").arg(++next_view_);
    else named_views_.insert(id);
    it = views_.insert(&item, {id, {}, {}, {}, {}});
    connect(&item, &QObject::destroyed, this, [this, key = &item] {
        const auto retired = views_.find(key);
        if (retired == views_.end()) return;
        for (const auto& connection : retired->connections) disconnect(connection);
        views_.erase(retired);
    });
    return it.value();
}

void SeriesViewObserver::observeLazyBaseline() {
    if (!ui_trace_on() || observed_before_expand_) return;
    observed_before_expand_ = true;
    const auto walk = [&](const auto& descend, QQuickItem& item) -> void {
        if (viewKind(item)) mounted_before_expand_.insert(viewFor(item).id);
        for (auto* child : item.childItems()) descend(descend, *child);
    };
    if (auto* root = window_.contentItem()) walk(walk, *root);
}

void SeriesViewObserver::writeHierarchy(const QList<QPointer<QQuickItem>>& page_buttons, const QJsonObject& active_state) {
    if (!ui_trace_on()) return;
    active_page_at_census_ = active_state.value("page").toString();
    active_tab_at_census_ = active_state.value("tab").toString();
    const auto locations = tabLocations(window_, page_buttons);
    QJsonArray objects;
    QHash<const QQuickItem*, Location> ownership;
    const auto walk = [&](const auto& descend, QQuickItem& item, Location location) -> void {
        const auto owner = locations.constFind(&item);
        if (owner != locations.constEnd()) location = owner.value();
        const QString name = item.objectName();
        if (!location.page.isEmpty() && name.startsWith(QLatin1String("sideBar.content."))) {
            location.tab = QStringLiteral("sidebar");
            location.sidebar_tab = name.section(u'.', -1);
            location.reachable = true;
        }
        if (const ViewKind* kind = viewKind(item)) {
            const QString id = viewFor(item).id;
            const QString type = QString::fromLatin1(kind->type);
            if (type == QLatin1String("DataTable") || type == QLatin1String("ReportTable")) observeTable(item, type);
            QJsonObject object{{"view", id}, {"type", type}, {"initialized", true},
                               {"page", location.page}, {"tab", location.tab}, {"ancestors_shown", shownChain(item)}};
            if (!location.sidebar_tab.isEmpty()) object.insert("sidebar_tab", location.sidebar_tab);
            objects.append(object);
            ownership.insert(&item, location);
        }
        for (QQuickItem* child : item.childItems()) descend(descend, *child, location);
    };
    if (auto* root = window_.contentItem()) walk(walk, *root, {});
    EDI_UI_TRACE("hierarchy", {{"active_page", active_state.value("page")}, {"active_tab", active_state.value("tab")},
                               {"objects", objects}});
    // A Loader can attach its item to the scene while another QObject owns it. Census membership includes both
    // live visual attachments and window-owned instances, independent of the hierarchy's tab and visibility fields.
    QJsonArray initialized;
    census_.clear();
    QSet<const QQuickItem*> counted;
    const auto count = [&](QQuickItem& item) {
        if (item.window() != &window_ || counted.contains(&item)) return;
        const ViewKind* kind = viewKind(item);
        if (!kind) return;
        counted.insert(&item);
        const QString id = viewFor(item).id;
        const QString kind_id = QString::fromLatin1(kind->kind);
        const QString type = QString::fromLatin1(kind->type);
        const auto location = ownership.value(&item);
        CensusView view;
        view.id = id;
        view.kind = kind_id;
        view.type = type;
        view.page = location.page;
        view.tab = location.tab;
        view.reachable = reachableView(item, location, type);
        view.item = &item;
        census_.append(view);
        initialized.append(QJsonObject{{"view", id}, {"kind", kind_id}, {"reachable", view.reachable}});
    };
    for (auto* item : window_.findChildren<QQuickItem*>()) {
        count(*item);
    }
    const auto count_visual = [&](const auto& descend, QQuickItem& item) -> void {
        count(item);
        for (auto* child : item.childItems()) descend(descend, *child);
    };
    if (auto* root = window_.contentItem()) count_visual(count_visual, *root);
    EDI_UI_TRACE("census", {{"views", initialized}});
    if (observed_before_expand_) {
        // The driver observed the native tree immediately before opening the measured-data group. Its retained
        // content now exists where the collapsed group's Loader held none.
        for (const CensusView& view : census_) {
            if (view.type == QLatin1String("MeasuredRangeGroup") && view.page == QLatin1String("experiment") &&
                !mounted_before_expand_.contains(view.id)) {
                EDI_UI_TRACE("lazy-created", {{"view", view.id}, {"kind", view.kind}});
            }
        }
    }
}

QJsonObject SeriesViewObserver::snapshotRow(const CensusView& view) const {
    QJsonObject row{{"view", view.id}, {"kind", view.kind}, {"reachable", view.reachable}};
    if (!view.item) return row;
    if (!view.input_hash.isEmpty()) {
        row.insert("input_hash", view.input_hash);
        row.insert("input_generation", view.input_generation);
    }

    QJsonObject counters = snapshotCounters(*view.item, view.type);
    if (view.id == QLatin1String("evolution")) {
        if (const auto* model = view.item->property("evolution").value<EvolutionViewModel*>()) {
            counters = {{"refreshes", model->traceCompletedRefreshes()}, {"uploads", evolution_.uploads},
                        {"generation", evolution_.consumed_generation}};
        }
    }
    if (view.id == QLatin1String("V12/report")) counters.insert("uploads", report_swaps_);
    // A table's rows are drawn as its model announces them: each announcement is a refresh and what it draws.
    if ((view.type == QLatin1String("DataTable") || view.type == QLatin1String("ReportTable")) &&
        table_changes_.contains(view.item.data())) {
        const qint64 changes = table_changes_.value(view.item.data());
        counters = {{"refreshes", changes}, {"uploads", changes}};
    }
    // A group draws nothing of its own: its tables' refreshes are its own.
    if (view.type == QLatin1String("ParametersGroup") || view.type == QLatin1String("ExperimentsGroup") ||
        view.type == QLatin1String("MeasuredRangeGroup")) {
        qint64 changes = 0;
        for (auto* table : view.item->findChildren<QQuickItem*>()) {
            if (table_changes_.contains(table)) changes += table_changes_.value(table);
        }
        counters = {{"refreshes", changes}, {"uploads", changes}};
    }
    for (auto it = counters.constBegin(); it != counters.constEnd(); ++it) row.insert(it.key(), it.value());

    const bool mounted = !view.page.isEmpty() && !view.tab.isEmpty();
    const bool selected = phase_ == Phase::Showing ||
                          (view.page == active_page_at_census_ &&
                           (view.tab == active_tab_at_census_ || view.tab == QLatin1String("sidebar")));
    row.insert("shown", mounted && selected && allShown(shownChain(*view.item)));
    return row;
}

void SeriesViewObserver::writeSnapshot(const char* event) const {
    if (!ui_trace_on() || census_.isEmpty()) return;
    QJsonArray snapshot;
    for (const CensusView& view : census_) snapshot.append(snapshotRow(view));
    EDI_UI_TRACE(event, {{"views", snapshot}});
}

void SeriesViewObserver::sampleInputs(bool before) {
    SeriesInputs inputs(project_, index_digest_);
    for (CensusView& view : census_) {
        if (!view.item) continue;
        const QString digest = inputs.digest(*view.item, view.type);
        if (before) {
            view.hidden = snapshotRow(view).value("shown") == false;
            view.input_hash = digest;
        } else {
            // Read the final input independently. An observed change here cannot supply an invalidation
            // that the native model did not report during the interval.
            recordSampledInput(view, digest, false);
        }
    }
}

void SeriesViewObserver::observeInputSources(CensusView& view) {
    if (!view.item) return;
    QQuickItem* item = view.item;
    auto& connections = viewFor(*item).connections;
    const auto observe = [this, item = QPointer<QQuickItem>(item)](bool invalidated) {
        if (item) recordInputChange(item, invalidated);
    };
    const auto observeTableInput = [this, &connections, observe](QQuickItem& table) {
        auto* model = inputModel(table);
        if (!model) return;
        const auto changed = [observe, observed = QPointer<QQuickItem>(&table), model] {
            if (observed && inputModel(*observed) == model) observe(true);
        };
        connections.append(connect(model, &QAbstractItemModel::dataChanged, this, changed));
        connections.append(connect(model, &QAbstractItemModel::rowsInserted, this, changed));
        connections.append(connect(model, &QAbstractItemModel::rowsRemoved, this, changed));
        connections.append(connect(model, &QAbstractItemModel::modelReset, this, changed));
        connections.append(connect(model, &QAbstractItemModel::layoutChanged, this, changed));
    };
    if (view.type == QLatin1String("PatternChart") || view.type == QLatin1String("MeasCalcChart") ||
        view.type == QLatin1String("SingleCrystalChart")) {
        auto* controller = view.type == QLatin1String("PatternChart") ? item->findChild<PatternChartController*>() : nullptr;
        const auto* experiment = controller ? controller->experiment() :
            qobject_cast<ExperimentViewModel*>(boundObject(*item, "experiment"));
        if (experiment) {
            connections.append(connect(experiment, &ExperimentViewModel::patternSourceChanged, this,
                [observe, item = QPointer<QQuickItem>(item), experiment, controller = QPointer<PatternChartController>(controller)] {
                if (!item) return;
                // A chart without a controller holds its points while its `shown` is false and draws once shown.
                if (controller ? controller->experiment() == experiment : boundObject(*item, "experiment") == experiment)
                    observe(bool(controller) || !item->property("shown").toBool());
            }));
        }
    } else if (view.type == QLatin1String("StructureView")) {
        const auto* controller = item->property("controller").value<StructureViewController*>();
        if (controller && controller->structure()) {
            connections.append(connect(controller->structure(), &StructureViewModel::sceneSourceChanged, this, [observe] {
                observe(true);
            }));
        }
    } else if (view.type == QLatin1String("CorrelationChart")) {
        const auto* model = qobject_cast<CorrelationViewModel*>(boundObject(*item, "correlations"));
        if (model) {
            // The chart's cells follow the model only while its `shown` is true, so a hidden change is held.
            const auto held = [observe, item = QPointer<QQuickItem>(item)] {
                if (item) observe(!item->property("shown").toBool());
            };
            connections.append(connect(model, &CorrelationViewModel::valuesChanged, this, held));
            connections.append(connect(model, &CorrelationViewModel::labelsChanged, this, held));
        }
    } else if (view.type == QLatin1String("DataTable")) {
        observeTableInput(*item);
    } else if (view.type == QLatin1String("ParametersGroup") || view.type == QLatin1String("ExperimentsGroup") ||
               view.type == QLatin1String("MeasuredRangeGroup")) {
        for (auto* child : item->findChildren<QQuickItem*>()) {
            const auto* kind = viewKind(*child);
            if (kind && QLatin1String(kind->type) == QLatin1String("DataTable")) observeTableInput(*child);
        }
    }
}

bool SeriesViewObserver::recordInputChange(const QQuickItem* item, bool invalidated, qint64 generation) {
    if (phase_ != Phase::Hidden) return false;
    const auto view = std::find_if(census_.begin(), census_.end(), [item](const CensusView& candidate) {
        return candidate.item.data() == item;
    });
    if (view == census_.end() || !view->item || view->input_hash.isEmpty()) return false;
    SeriesInputs inputs(project_, index_digest_);
    return recordSampledInput(*view, inputs.digest(*view->item, view->type), invalidated, generation);
}

bool SeriesViewObserver::recordSampledInput(CensusView& view, const QString& after, bool invalidated, qint64 generation) {
    if (after.isEmpty() || after == view.input_hash) return false;
    const QString before = std::exchange(view.input_hash, after);
    view.input_generation = generation >= 0 ? generation : view.input_generation + 1;
    EDI_UI_TRACE("input-change", {{"view", view.id}, {"generation", view.input_generation},
                                  {"before_hash", before}, {"after_hash", after}});
    if (invalidated && view.hidden) {
        view.newest_invalidated_input = view.input_generation;
        EDI_UI_TRACE("invalidate", {{"view", view.id}, {"generation", view.input_generation}, {"after_hash", after}});
    }
    return true;
}

QList<QQuickItem*> SeriesViewObserver::pendingShownViews() const {
    QList<QQuickItem*> pending;
    if (phase_ != Phase::Showing) return pending;
    for (const CensusView& view : census_) {
        if (view.item && view.hidden && view.reachable && !view.observed_shown) pending.append(view.item);
    }
    return pending;
}

void SeriesViewObserver::beginHiddenInterval() {
    if (phase_ != Phase::Setup || census_.isEmpty()) return;
    sampleInputs(true);
    for (CensusView& view : census_) observeInputSources(view);
    writeSnapshot("hidden-before");
    phase_ = Phase::Hidden;
}

void SeriesViewObserver::finishHiddenInterval() {
    if (phase_ != Phase::Hidden) return;
    sampleInputs(false);
    writeSnapshot("hidden-after");
    for (CensusView& view : census_) view.hidden_end = snapshotRow(view);
    phase_ = Phase::Showing;
}

void SeriesViewObserver::recordEvolutionInvalidation(qint64 index_end) {
    if (phase_ != Phase::Hidden || !project_ || results_generation_ == 0 || last_changed_index_end_ != index_end ||
        evolution_.wanted_generation == results_generation_) return;
    for (const CensusView& view : census_) {
        if (!view.item || view.type != QLatin1String("EvolutionChart") ||
            boundObject(*view.item, "evolution") != project_->evolution()) continue;
        if (recordInputChange(view.item, true, results_generation_) && view.id == QLatin1String("evolution") && view.hidden) {
            evolution_.wanted_generation = results_generation_;
            evolution_.wanted_index_end = index_end;
        }
    }
}

void SeriesViewObserver::recordReportInvalidation(qint64 index_end, qint64 project_revision) {
    if (phase_ != Phase::Hidden) return;
    for (const CensusView& view : census_) {
        const bool preview = view.id == QLatin1String("V12/report");
        if (!preview && view.type != QLatin1String("ReportTable")) continue;
        if (recordInputChange(view.item, true) && preview) {
            report_wanted_index_end_ = index_end;
            report_wanted_project_revision_ = project_revision;
        }
    }
}

void SeriesViewObserver::observeVisibleViews(qint64 last_swapped_frame) {
    if (phase_ != Phase::Showing) return;
    for (CensusView& view : census_) {
        if (!view.item || !view.hidden || !view.reachable || view.after_show) continue;
        const bool shown = allShown(shownChain(*view.item));
        if (!shown) {
            view.exposure_frame = -1;
            if (!view.before_show) {
                EDI_UI_TRACE("shown-before", snapshotRow(view));
                view.before_show = true;
            }
            continue;
        }
        if (view.exposure_frame < 0) view.exposure_frame = last_swapped_frame;
        if (last_swapped_frame <= view.exposure_frame) continue;
        bool consumed_requested_input = false;
        bool settled = false;
        if (view.id == QLatin1String("evolution")) {
            if (const auto* model = view.item->property("evolution").value<EvolutionViewModel*>()) {
                // The receipt verifies the actual layers uploaded the accepted result as one view.
                const qint64 upload = model->traceConsumedWork().value("generation").toInteger();
                if (upload > evolution_.last_upload) {
                    evolution_.last_upload = upload;
                    ++evolution_.uploads;
                    if (model->traceViewState().value("index_end").toInteger() == evolution_.wanted_index_end)
                        evolution_.consumed_generation = evolution_.wanted_generation;
                }
                consumed_requested_input = evolution_.wanted_generation > 0 &&
                                           evolution_.consumed_generation == evolution_.wanted_generation;
                settled = !model->traceViewState().value("dirty").toBool();
            }
        } else if (view.id == QLatin1String("V12/report")) {
            if (const auto* model = qobject_cast<ReportViewModel*>(boundObject(*view.item, "report"))) {
                const qint64 generation = model->traceCurrentWork().value("generation").toInteger();
                const QVariantList sections = boundValue(*view.item, "sections").toList();
                if (generation > 0 && !sections.isEmpty() && sections == model->traceAcceptedModel().value("sections").toList()) {
                    if (observed_report_generation_ != generation) {
                        observed_report_generation_ = generation;
                        observed_report_frame_ = last_swapped_frame;
                    } else if (observed_report_frame_ >= 0 && last_swapped_frame > observed_report_frame_) {
                        ++report_swaps_;
                        observed_report_frame_ = -1;
                    }
                    consumed_requested_input = observed_report_frame_ < 0 &&
                        model->traceViewState().value("index_end").toInteger() == report_wanted_index_end_ &&
                        model->traceAcceptedProjectRevision() == report_wanted_project_revision_;
                } else if (observed_report_frame_ >= 0) {
                    observed_report_generation_ = 0;
                    observed_report_frame_ = -1;
                }
                settled = !model->traceViewState().value("dirty").toBool();
            }
        } else if (view.type == QLatin1String("PatternChart")) {
            const auto* chart = view.item->findChild<PatternChartController*>();
            // Drawn from the experiment's newest source. After a fit the source is captured, not computed by a job,
            // so no job names this chart.
            consumed_requested_input = chart && chart->experiment() && chart->current() &&
                chart->traceSourceGeneration() == static_cast<qint64>(chart->experiment()->patternGeneration());
            settled = chart && chart->current();
        } else if (const auto* report = view.type == QLatin1String("ReportTable") ? reportOf(*view.item) : nullptr) {
            syncTableModel(*view.item);
            // The title block states what the project knows until the report is made; filling in the rest is one refresh.
            settled = !report->traceViewState().value("dirty").toBool();
            if (settled && filling_tables_.remove(view.item.data())) ++table_changes_[view.item.data()];
            consumed_requested_input = settled &&
                report->traceViewState().value("index_end").toInteger() == report_wanted_index_end_ &&
                report->traceAcceptedProjectRevision() == report_wanted_project_revision_;
        } else if (view.type == QLatin1String("DataTable") || view.type == QLatin1String("ReportTable")) {
            // A table's rows are drawn from its model as they change; there is no build to wait for. What it shows is
            // checked against the newest sampled input below.
            syncTableModel(*view.item);
            settled = table_changes_.contains(view.item.data());
            consumed_requested_input = settled;
        } else if (view.type == QLatin1String("ParametersGroup") || view.type == QLatin1String("ExperimentsGroup") ||
                   view.type == QLatin1String("MeasuredRangeGroup")) {
            settled = true;
            for (auto* table : view.item->findChildren<QQuickItem*>()) {
                if (!table_changes_.contains(table)) continue;
                syncTableModel(*table);
            }
            consumed_requested_input = settled;
        } else if (view.type == QLatin1String("MeasCalcChart") || view.type == QLatin1String("SingleCrystalChart")) {
            const auto layers = view.item->findChildren<MeasuredLayer*>();
            settled = !layers.isEmpty() && std::all_of(layers.cbegin(), layers.cend(), [](const MeasuredLayer* layer) {
                return layer->traceUploadedRevision() == layer->revision();
            });
            // The chart reads its experiment's newest points when shown; uploaded, they are what it consumed.
            consumed_requested_input = settled;
        } else if (view.type == QLatin1String("CorrelationChart")) {
            const auto* model = qobject_cast<CorrelationViewModel*>(boundObject(*view.item, "correlations"));
            // A QML `var` holds the model's list as a JavaScript array.
            // The model's typed lists and the QML array are compared element by element.
            const auto plain = [](const QVariant& given) {
                const QVariant value =
                    given.metaType() == QMetaType::fromType<QJSValue>() ? given.value<QJSValue>().toVariant() : given;
                QVariantList items;
                if (value.canConvert<QVariantList>()) {
                    for (const QVariant& item : value.toList()) items.append(item.toString());
                }
                return items;
            };
            settled = model && plain(view.item->property("values")) == plain(model->property("values")) &&
                      plain(view.item->property("labels")) == plain(model->property("labels"));
            consumed_requested_input = settled;
        } else if (view.type == QLatin1String("StructureView")) {
            const auto* controller = view.item->property("controller").value<StructureViewController*>();
            settled = controller && controller->current();
            consumed_requested_input = settled;
        } else if (view.type == QLatin1String("ScanViewChart")) {
            const auto* layer = view.item->findChild<ScanLayer*>();
            settled = layer && layer->traceSettled();
            consumed_requested_input = settled;
        }
        QJsonObject row = snapshotRow(view);
        const bool complete_counters = view.hidden_end.value("refreshes").isDouble() &&
            view.hidden_end.value("uploads").isDouble() && row.value("refreshes").isDouble() && row.value("uploads").isDouble();
        const qint64 refreshes = row.value("refreshes").toInteger() - view.hidden_end.value("refreshes").toInteger();
        const qint64 uploads = row.value("uploads").toInteger() - view.hidden_end.value("uploads").toInteger();
        const bool changed = view.input_generation > 0;
        const qint64 wanted = view.id == QLatin1String("evolution") ? evolution_.wanted_generation : view.newest_invalidated_input;
        // A view never drawn before it was hidden (a page not visited yet) draws at most once when first shown, even
        // with no change to its input; one drawn before must show what it drew.
        const bool never_drawn = view.hidden_end.value("refreshes").toInteger() == 0 &&
                                 view.hidden_end.value("uploads").toInteger() == 0;
        const bool finished = view.before_show && complete_counters && settled &&
            (changed ? consumed_requested_input && wanted == view.input_generation && refreshes == 1 && uploads == 1
             : never_drawn ? refreshes == uploads && refreshes <= 1
                           : refreshes == 0 && uploads == 0);
        if (!finished) {
            // Why a shown view has not settled its catch-up yet, written to stderr once per change of state (the app
            // log keeps only warnings).
            const QString state = QStringLiteral("before %1 counters %2 settled %3 consumed %4 refreshes %5 uploads %6 "
                                                 "input %7 wanted %8")
                                      .arg(view.before_show).arg(complete_counters).arg(settled)
                                      .arg(consumed_requested_input).arg(refreshes).arg(uploads)
                                      .arg(view.input_generation).arg(wanted);
            if (state != view.pending_state) {
                view.pending_state = state;
                std::fprintf(stderr, "series check: %s (%s) waits: %s\n", qPrintable(view.id), qPrintable(view.type),
                             qPrintable(state));
            }
        }
        if (view.observed_shown && !finished) continue;
        // The current source is independently re-read after a frame in which the view remained actually exposed.
        SeriesInputs inputs(project_, index_digest_);
        const QString presented_source = inputs.digest(*view.item, view.type);
        row.insert("frame", last_swapped_frame);
        if (!presented_source.isEmpty()) row.insert("shown_input_hash", presented_source);
        if (!view.observed_shown) {
            view.observed_shown = true;
            EDI_UI_TRACE("show", row);
        }
        if (finished && (presented_source.isEmpty() || presented_source != view.input_hash) &&
            view.pending_state != QLatin1String("source")) {
            view.pending_state = QStringLiteral("source");
            std::fprintf(stderr, "series check: %s (%s) waits: the shown input differs from the last sampled one\n",
                         qPrintable(view.id), qPrintable(view.type));
        }
        if (finished && !presented_source.isEmpty() && presented_source == view.input_hash) {
            row.insert("generation", view.input_generation);
            row.insert("wanted_generation", wanted);
            EDI_UI_TRACE("shown-after", row);
            view.after_show = true;
        }
    }
}

void SeriesViewObserver::observeTable(QQuickItem& item, const QString& type) {
    table_changes_.insert(&item, table_changes_.value(&item));
    QQuickItem* holder = modelHolder(item, type);
    if (!holder) return;
    viewFor(item).holder = holder;
    if (auto* model = displayedModel(*holder)) observeModel(*model, item);
}

void SeriesViewObserver::syncTableModel(QQuickItem& item) {
    View& view = viewFor(item);
    if (!view.holder) return;
    // Rows drawn from another model (a hidden table's source set again when shown) are one refresh.
    auto* model = displayedModel(*view.holder);
    if (!model || model == view.model) return;
    countTableChange(item);
    observeModel(*model, item);
}

void SeriesViewObserver::countTableChange(const QQuickItem& item) {
    const auto* kind = viewKind(item);
    if (phase_ == Phase::Showing && kind && QLatin1String(kind->type) == QLatin1String("ReportTable") && reportOf(item))
        filling_tables_.insert(&item);
    else
        ++table_changes_[&item];
}

void SeriesViewObserver::observeModel(QAbstractItemModel& model, QQuickItem& item) {
    View& view = viewFor(item);
    if (view.model == &model) return;
    for (const auto& connection : view.model_connections) disconnect(connection);
    view.model_connections.clear();
    view.model = &model;
    table_changes_.insert(&item, table_changes_.value(&item));
    const auto counted = [this, item = QPointer<QQuickItem>(&item), &model] {
        if (!item) return false;
        const auto* holder = viewFor(*item).holder.data();
        if (displayedModel(holder ? *holder : *item) != &model) return false;
        countTableChange(*item);
        return true;
    };
    const auto write = [id = view.id, counted](const char* operation, int first, int last, int rows) {
        if (counted()) writeRange(id, operation, first, last, rows);
    };
    view.model_connections.append(connect(&model, &QAbstractItemModel::modelReset, this, [counted] { counted(); }));
    view.model_connections.append(connect(&model, &QAbstractItemModel::layoutChanged, this, [counted] { counted(); }));
    view.model_connections.append(connect(&model, &QAbstractItemModel::dataChanged, this,
        [write, &model](const QModelIndex& first, const QModelIndex& last) {
            if (first.isValid() && last.isValid() && !first.parent().isValid() && !last.parent().isValid())
                write("dataChanged", first.row(), last.row(), model.rowCount());
        }));
    view.model_connections.append(connect(&model, &QAbstractItemModel::rowsInserted, this,
        [write, &model](const QModelIndex& parent, int first, int last) {
            if (!parent.isValid()) write("insert", first, last, model.rowCount());
        }));
    view.model_connections.append(connect(&model, &QAbstractItemModel::rowsRemoved, this,
        [write, &model](const QModelIndex& parent, int first, int last) {
            // Qt's removal indices address the model as it was before the removal.
            if (!parent.isValid()) write("remove", first, last, model.rowCount() + last - first + 1);
        }));
}

void SeriesViewObserver::applyRowDigest(int row, std::optional<quint64> digest) {
    auto& previous = row_digests_[static_cast<std::size_t>(row)];
    if (previous == digest) return;
    // Hash each accepted row's indexed content digest with its dataset position. A ranged model change can then
    // remove old contributions and add new ones without rereading the scan or walking its other rows on the GUI.
    const auto combine = [this, row](quint64 identity) {
        const QByteArray key = QByteArray::number(row) + ':' + QByteArray::number(identity, 16);
        const QByteArray contribution = QCryptographicHash::hash(key, QCryptographicHash::Sha256);
        for (qsizetype i = 0; i < contribution.size(); ++i)
            index_digest_[i] = static_cast<char>(index_digest_.at(i) ^ contribution.at(i));
    };
    if (previous) combine(*previous);
    if (digest) combine(*digest);
    previous = digest;
}

void SeriesViewObserver::observeScanResults(ProjectViewModel& project) {
    if (!ui_trace_on()) return;
    project_ = &project;
    disconnect(results_connection_);
    disconnect(evolution_connection_);
    disconnect(report_connection_);
    const auto* session = project.scanSession();
    auto* model = project.experiments();
    if (!session || !model || !session->index().error.empty() || !project.fit()) return;

    const auto& rows = session->index().rows;
    row_digests_.assign(rows.size(), std::nullopt);
    index_digest_ = QCryptographicHash::hash(QByteArray::number(static_cast<qulonglong>(rows.size())),
                                             QCryptographicHash::Sha256);
    for (std::size_t row = 0; row < rows.size(); ++row) applyRowDigest(static_cast<int>(row), indexedRowDigest(rows[row]));
    results_connection_ = connect(model, &QAbstractItemModel::dataChanged, this,
        [this, project = QPointer<ProjectViewModel>(&project)](const QModelIndex& first, const QModelIndex& last) {
            if (!project || !project->fit() || !project->fit()->running() || !first.isValid() || !last.isValid() ||
                first.parent().isValid() || last.parent().isValid()) return;
            const auto* current_session = project->scanSession();
            if (!current_session || !current_session->index().error.empty()) return;
            const auto& current_rows = current_session->index().rows;
            if (current_rows.size() != row_digests_.size() || first.row() < 0 ||
                last.row() < first.row() || static_cast<std::size_t>(last.row()) >= current_rows.size()) return;
            const QByteArray before = index_digest_;
            for (int row = first.row(); row <= last.row(); ++row)
                applyRowDigest(row, indexedRowDigest(current_rows[static_cast<std::size_t>(row)]));
            if (before == index_digest_ || phase_ != Phase::Hidden) return;
            last_changed_index_end_ = current_session->index().end;
            EDI_UI_TRACE("data-change", {{"generation", ++results_generation_},
                                         {"before_hash", QString::fromLatin1(before.toHex())},
                                         {"after_hash", QString::fromLatin1(index_digest_.toHex())}});
        });
    if (auto* evolution = project.evolution()) {
        evolution_connection_ = connect(evolution, &EvolutionViewModel::traceIndexInvalidated,
                                        this, &SeriesViewObserver::recordEvolutionInvalidation);
    }
    if (auto* report = project.report()) {
        report_connection_ = connect(report, &ReportViewModel::traceIndexInvalidated,
                                      this, &SeriesViewObserver::recordReportInvalidation);
    }
}

}  // namespace edi_app
#endif
