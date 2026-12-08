// SPDX-License-Identifier: BSD-3-Clause
#include "series_view_observer.hpp"

#if EDI_UI_INSTRUMENTATION
#include <QAbstractItemModel>
#include <QCryptographicHash>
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

#include "evolution_view_model.hpp"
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

QQuickItem* tabContainer(QQuickItem* item) {
    for (auto* parent = item ? item->parentItem() : nullptr; parent; parent = parent->parentItem()) {
        if (parent->metaObject()->indexOfMethod("itemAt(int)") >= 0) return parent;
    }
    return nullptr;
}

void addTabRoots(QHash<const QQuickItem*, Location>& locations, const QString& page,
                 const QQmlListReference& buttons, const QQmlListReference& items, QQuickItem* swipe, bool sidebar = false) {
    if (!buttons.canCount() || !buttons.canAt()) return;
    for (int index = 0; index < buttons.count(); ++index) {
        const QObject* button = buttons.at(index);
        if (!button || button->objectName().isEmpty()) continue;
        auto* item = items.canCount() && items.canAt() && index < items.count()
                         ? qobject_cast<QQuickItem*>(items.at(index))
                         : nullptr;
        if (!item && swipe) {
            if (!QMetaObject::invokeMethod(swipe, "itemAt", Qt::DirectConnection,
                                           Q_RETURN_ARG(QQuickItem*, item), Q_ARG(int, index))) continue;
        }
        if (!item) continue;
        const QString key = button->objectName().section(QLatin1Char('.'), -1).toLower();
        locations.insert(item, sidebar ? Location{page, QStringLiteral("sidebar"), key} : Location{page, key, {}});
    }
}

QHash<const QQuickItem*, Location> tabLocations(const QList<QPointer<QQuickItem>>& page_buttons) {
    QHash<const QQuickItem*, Location> locations;
    for (const auto& button : page_buttons) {
        if (!button) continue;
        const auto* loader = quickProperty(*button, "page");
        auto* page = loader ? quickProperty(*loader, "item") : nullptr;
        if (!page) continue;
        const QString name = page->property("pageName").toString();
        if (name.isEmpty()) continue;
        locations.insert(page, {name, {}, {}});
        if (auto* main = quickProperty(*page, "pageViewItem")) {
            addTabRoots(locations, name, QQmlListReference(main, "tabs"), {},
                        quickProperty(*main, "pagesView"));
        } else {
            addTabRoots(locations, name, QQmlListReference(page, "mainTabs"), QQmlListReference(page, "mainItems"),
                        quickProperty(*page, "defaultMainPages"));
        }
        if (auto* sidebar = quickProperty(*page, "sideBar"))
            addTabRoots(locations, name, QQmlListReference(sidebar, "tabs"), QQmlListReference(sidebar, "items"),
                        tabContainer(quickProperty(*page, "displayedSidebarItem")), true);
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
        return {{"refreshes", controller->revision()}};
    }
    if (kind == QLatin1String("ScanViewChart")) {
        const auto* layer = item.findChild<ScanLayer*>();
        if (!layer) return {};
        return {{"refreshes", layer->traceBuildCount()}};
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
        return {{"generation", model->traceViewState().value("generation")}};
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
    it = views_.insert(&item, {id, {}, {}});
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
    const auto locations = tabLocations(page_buttons);
    QJsonArray objects;
    QHash<const QQuickItem*, Location> ownership;
    const auto walk = [&](const auto& descend, QQuickItem& item, Location location) -> void {
        const auto owner = locations.constFind(&item);
        if (owner != locations.constEnd()) location = owner.value();
        if (const ViewKind* kind = viewKind(item)) {
            const QString id = viewFor(item).id;
            const QString type = QString::fromLatin1(kind->type);
            if (type == QLatin1String("DataTable")) {
                if (auto* model = displayedModel(item)) observeModel(*model, item);
            }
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
        census_.append({id, kind_id, type, location.page, location.tab, &item});
        initialized.append(QJsonObject{{"view", id}, {"kind", kind_id}});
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
    QJsonObject row{{"view", view.id}, {"kind", view.kind}};
    if (!view.item) return row;

    QJsonObject counters = snapshotCounters(*view.item, view.type);
    if (view.id == QLatin1String("evolution")) {
        if (const auto* model = view.item->property("evolution").value<EvolutionViewModel*>()) {
            counters = {{"refreshes", model->traceCompletedRefreshes()}, {"uploads", evolution_.uploads},
                        {"generation", evolution_.consumed_generation}};
        }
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

void SeriesViewObserver::beginHiddenInterval() {
    if (phase_ != Phase::Setup || census_.isEmpty()) return;
    writeSnapshot("hidden-before");
    phase_ = Phase::Hidden;
}

void SeriesViewObserver::finishHiddenInterval() {
    if (phase_ != Phase::Hidden) return;
    writeSnapshot("hidden-after");
    for (const CensusView& view : census_) {
        if (view.id == QLatin1String("evolution")) evolution_.hidden_end = snapshotRow(view);
    }
    phase_ = Phase::Showing;
}

void SeriesViewObserver::recordEvolutionInvalidation(qint64 index_end) {
    if (phase_ != Phase::Hidden || results_generation_ == 0 || last_changed_index_end_ != index_end ||
        evolution_.wanted_generation == results_generation_) return;
    for (const CensusView& view : census_) {
        if (view.id != QLatin1String("evolution") || snapshotRow(view).value("shown") != false) continue;
        evolution_.wanted_generation = results_generation_;
        evolution_.wanted_index_end = index_end;
        EDI_UI_TRACE("invalidate", {{"view", view.id}, {"generation", results_generation_},
                                    {"after_hash", QString::fromLatin1(index_digest_.toHex())}});
        break;
    }
}

void SeriesViewObserver::observeVisibleViews() {
    for (const CensusView& view : census_) {
        if (view.id != QLatin1String("evolution") || !view.item) continue;
        const auto* model = view.item->property("evolution").value<EvolutionViewModel*>();
        if (!model) return;
        // The model's receipt verifies the actual native layers uploaded the accepted result as a single view.
        const QJsonObject consumed = model->traceConsumedWork();
        const qint64 upload = consumed.value("generation").toInteger();
        if (upload > evolution_.last_upload) {
            evolution_.last_upload = upload;
            ++evolution_.uploads;
            if (model->traceViewState().value("index_end").toInteger() == evolution_.wanted_index_end)
                evolution_.consumed_generation = evolution_.wanted_generation;
        }

        if (phase_ != Phase::Showing || evolution_.wanted_generation == 0 || evolution_.after_show ||
            evolution_.hidden_end.value("shown") != false) return;
        QJsonObject row = snapshotRow(view);
        if (!evolution_.before_show) {
            if (row.value("shown") != false || row.value("refreshes") != evolution_.hidden_end.value("refreshes") ||
                row.value("uploads") != evolution_.hidden_end.value("uploads")) return;
            EDI_UI_TRACE("shown-before", row);
            evolution_.before_show = true;
            return;
        }
        if (row.value("shown") != true || evolution_.consumed_generation != evolution_.wanted_generation ||
            row.value("refreshes").toInteger() != evolution_.hidden_end.value("refreshes").toInteger() + 1 ||
            row.value("uploads").toInteger() != evolution_.hidden_end.value("uploads").toInteger() + 1) return;
        row.insert("wanted_generation", evolution_.wanted_generation);
        EDI_UI_TRACE("shown-after", row);
        evolution_.after_show = true;
        return;
    }
}

void SeriesViewObserver::observeModel(QAbstractItemModel& model, QQuickItem& item) {
    View& view = viewFor(item);
    if (view.model == &model) return;
    for (const auto& connection : view.connections) disconnect(connection);
    view.connections.clear();
    view.model = &model;
    const auto write = [id = view.id, item = QPointer<QQuickItem>(&item), &model](const char* operation, int first,
                                                                                int last, int rows) {
        if (item && displayedModel(*item) == &model) writeRange(id, operation, first, last, rows);
    };
    view.connections.append(connect(&model, &QAbstractItemModel::dataChanged, this,
        [write, &model](const QModelIndex& first, const QModelIndex& last) {
            if (first.isValid() && last.isValid() && !first.parent().isValid() && !last.parent().isValid())
                write("dataChanged", first.row(), last.row(), model.rowCount());
        }));
    view.connections.append(connect(&model, &QAbstractItemModel::rowsInserted, this,
        [write, &model](const QModelIndex& parent, int first, int last) {
            if (!parent.isValid()) write("insert", first, last, model.rowCount());
        }));
    view.connections.append(connect(&model, &QAbstractItemModel::rowsRemoved, this,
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
    disconnect(results_connection_);
    disconnect(evolution_connection_);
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
}

}  // namespace edi_app
#endif
