// SPDX-License-Identifier: BSD-3-Clause
#include "tab_content_observer.hpp"

#if EDI_UI_INSTRUMENTATION

#include <QCryptographicHash>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QQuickItem>
#include <cmath>

#include "block_text.hpp"
#include "experiment_view_model.hpp"
#include "measured_layer.hpp"
#include "pattern_chart_controller.hpp"
#include "project_view_model.hpp"
#include "scan_layer.hpp"
#include "scan_session.hpp"
#include "structure_view_controller.hpp"

namespace edi_app {

namespace {

template <typename Model>
Model* attached(const QObject* object, const char* property) {
    return object ? object->property(property).value<Model*>() : nullptr;
}

QVariant read_value(const QObject& object, const char* property) {
    const QVariant v = object.property(property);
    if (v.metaType() == QMetaType::fromType<QJSValue>()) return v.value<QJSValue>().toVariant();
    return v;
}

QJsonObject identity(const QObject* model, qint64 generation) {
    if (!model) return {};
    return {{"data", QString::number(reinterpret_cast<quintptr>(model), 16)}, {"generation", generation}};
}

QJsonObject calculated(const ExperimentViewModel* model) {
    if (!model) return {};
    const auto& pattern = model->patternSource();
    if (!pattern.current || !pattern.calc || pattern.calc->empty()) return {};
    return identity(model, static_cast<qint64>(model->patternGeneration()));
}

QJsonObject fitted_correlations(const ProjectViewModel& project) {
    const auto* session = project.scanSession();
    const auto& record = project.savedModel().fit_result;
    std::string file;
    if (session) {
        const auto& files = session->datasets().files;
        const auto selected = project.currentExperimentIndex();
        if (selected < 0 || static_cast<std::size_t>(selected) >= files.size()) return {};
        file = files[static_cast<std::size_t>(selected)];
        const auto result = record.scan_results.find(file);
        if (result != record.scan_results.end()) {
            if (!result->second) return {};
            if (result->second->correlations) return CorrelationViewModel::traceSource(*result->second->correlations);
            return CorrelationViewModel::traceSource(result->second->read_rows);
        }
    }
    std::vector<std::shared_ptr<const edi::FitParameterCorrelation>> rows;
    for (const auto& row : record.correlations) {
        if (row->file_path.value() == file) rows.push_back(row);
    }
    return CorrelationViewModel::traceSource(rows);
}

const QObject* page_model(const QQuickItem* page_item, const QString& page) {
    if (page == QLatin1String("structure")) return attached<StructureViewModel>(page_item, "structure");
    if (page == QLatin1String("experiment")) return attached<ExperimentViewModel>(page_item, "experiment");
    if (page == QLatin1String("analysis")) return attached<AnalysisViewModel>(page_item, "analysis");
    if (page == QLatin1String("report")) return attached<ReportViewModel>(page_item, "report");
    return attached<ProjectViewModel>(page_item, "project");
}

const QObject* selected_page_model(const ProjectViewModel& project, const QString& page) {
    if (page == QLatin1String("structure")) return project.currentStructure();
    if (page == QLatin1String("experiment")) return project.currentExperiment();
    if (page == QLatin1String("analysis")) return project.analysis();
    if (page == QLatin1String("report")) return project.report();
    return &project;
}

const BlockText* selected_text(const ProjectViewModel& project, const QString& page) {
    if (page == QLatin1String("structure")) return project.currentStructure() ? project.currentStructure()->text() : nullptr;
    if (page == QLatin1String("experiment")) return project.currentExperiment() ? project.currentExperiment()->text() : nullptr;
    if (page == QLatin1String("analysis")) return project.analysis()->text();
    if (page == QLatin1String("report")) return project.reportText();
    return project.metadataText();
}

bool shown(const QQuickItem& item) {
    if (!item.isVisible() || item.width() <= 0 || item.height() <= 0) return false;
    for (auto* parent = &item; parent; parent = parent->parentItem()) {
        const QVariant flag = parent->property("shown");
        if (parent->opacity() <= 0 || (flag.metaType().id() == QMetaType::Bool && !flag.toBool())) return false;
    }
    return true;
}

QJsonObject hashed(qsizetype count, QByteArrayView data) {
    return {{"count", count},
            {"digest", QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex())}};
}

QJsonObject hashed(const QString& text) {
    return hashed(text.size(), text.toUtf8());
}

QJsonObject hashed(const QVariantList& values) {
    return hashed(values.size(), QJsonDocument(QJsonArray::fromVariantList(values)).toJson(QJsonDocument::Compact));
}

QJsonObject shown_text(const QQuickItem& root, const QList<const char*>& names) {
    QVariantList shown_values;
    qsizetype characters = 0;
    for (const char* name : names) {
        const auto* item = root.findChild<QQuickItem*>(QString::fromLatin1(name));
        if (!item || !shown(*item)) continue;
        const QString text = item->property("text").toString();
        shown_values.append(text);
        characters += text.size();
    }
    return hashed(characters, QJsonDocument(QJsonArray::fromVariantList(shown_values)).toJson(QJsonDocument::Compact));
}

QVariantList shown_controls(const QQuickItem& root) {
    QVariantList values;
    const auto walk = [&](const auto& self, const QQuickItem& parent) -> void {
        for (const auto* item : parent.childItems()) {
            if (!shown(*item)) continue;
            QVariantMap control;
            for (const char* property : {"text", "checked", "value", "currentIndex"}) {
                const QVariant v = item->property(property);
                if (v.isValid()) control.insert(QString::fromLatin1(property), v);
            }
            if (!control.isEmpty()) {
                control.insert("object", item->objectName());
                control.insert("class", QString::fromLatin1(item->metaObject()->className()).section(u'_', 0, 0));
                values.append(control);
            }
            self(self, *item);
        }
    };
    walk(walk, root);
    return values;
}

QJsonObject meas_calc_payload(const QQuickItem& root, bool consumed) {
    const auto* layer = root.findChild<MeasuredLayer*>(QStringLiteral("measCalc.points"));
    if (consumed && !layer) return {};
    const QVariantMap values = consumed ? QVariantMap{} : read_value(root, "values").toMap();
    const auto calc = values.value("calc").toList();
    const auto meas = values.value("meas").toList();
    const auto su = values.value("su").toList();
    const qsizetype count = consumed ? layer->count() : calc.size();
    if (!count || (!consumed && (meas.size() != count || su.size() != count))) return {};
    QCryptographicHash digest(QCryptographicHash::Sha256);
    for (qsizetype i = 0; i < count; ++i) {
        if (consumed) {
            const auto& point = layer->points()[i];
            const double row[]{point.x(), point.y(), layer->lowEnds()[i], layer->highEnds()[i]};
            digest.addData(QByteArrayView(reinterpret_cast<const char*>(row), sizeof(row)));
        } else {
            const double sigma = su[i].toDouble();
            const double bar = std::isfinite(sigma) ? sigma : 0.0;
            const double measured = meas[i].toDouble();
            const double row[]{calc[i].toDouble(), measured, measured - bar, measured + bar};
            digest.addData(QByteArrayView(reinterpret_cast<const char*>(row), sizeof(row)));
        }
    }
    return {{"count", count}, {"digest", QString::fromLatin1(digest.result().toHex())}};
}

void add_geometry(QJsonObject& payload, const QQuickItem& root) {
    const QRectF rect = root.mapRectToScene(QRectF(0, 0, root.width(), root.height()));
    payload.insert("geometry", QJsonArray{rect.x(), rect.y(), rect.width(), rect.height()});
    payload.insert("visible", shown(root) && root.window() && !rect.isEmpty());
    int loading = 0;
    int visual_count = int(root.flags().testFlag(QQuickItem::ItemHasContents) && shown(root));
    const auto walk = [&](const auto& self, const QQuickItem& item) -> void {
        for (const auto* child : item.childItems()) {
            const QString type = QString::fromLatin1(child->metaObject()->className());
            if (type.startsWith(QLatin1String("QQuickLoader")) && child->property("status").toInt() == 2) ++loading;
            if (child->flags().testFlag(QQuickItem::ItemHasContents) && shown(*child)) ++visual_count;
            self(self, *child);
        }
    };
    walk(walk, root);
    payload.insert("loading", loading);
    if (!payload.contains("pending")) payload.insert("pending", 0);
    payload.insert("visual_count", visual_count);
}

}  // namespace

TabContentSample sample_tab_content(QQuickItem& root, const QQuickItem* page_item,
                                   const ProjectViewModel& project, const QString& input,
                                   const QString& page, const QString& kind, bool consumed) {
    const qint64 revision = static_cast<qint64>(project.revision());
    TabContentSample sample;
    QString stage = QStringLiteral("model");
    QString mode = QStringLiteral("data");
    QString unit;
    if (kind == QLatin1String("HomePage") || kind == QLatin1String("DescriptionTab") || kind == QLatin1String("ReportPreview")) {
        sample.role = QStringLiteral("project");
        sample.binding = identity(&project, revision);
        if (kind == QLatin1String("HomePage")) {
            sample.source = identity(&project, revision);
            sample.payload = hashed(shown_controls(root));
            mode = QStringLiteral("static");
            unit = QStringLiteral("items");
        } else if (kind == QLatin1String("DescriptionTab")) {
            const auto* held = attached<ProjectViewModel>(&root, "project");
            sample.source = identity(held, held ? static_cast<qint64>(held->revision()) : 0);
            sample.payload = shown_text(root, {"project.name", "project.title", "project.authors", "project.description",
                                               "project.location", "project.structures", "project.experiments"});
            unit = QStringLiteral("characters");
        } else {
            auto* held = attached<ReportViewModel>(&root, "report");
            if (held && held == project.report()) {
                sample.source = identity(&project, held->traceAcceptedProjectRevision());
                const auto sections = consumed ? read_value(root, "sections") : held->traceAcceptedModel().value("sections");
                sample.payload = hashed(sections.toList());
                sample.payload.insert("pending", int(held->traceViewState().value("dirty").toBool()));
            }
            unit = QStringLiteral("sections");
        }
    } else if (kind == QLatin1String("TextTab")) {
        sample.role = QStringLiteral("block");
        sample.binding = identity(selected_text(project, page), revision);
        auto* held = attached<BlockText>(&root, "shownSource");
        if (held) {
            sample.source = identity(held, revision);
            const auto* editor = root.findChild<QQuickItem*>(QStringLiteral("text.view"));
            if (!consumed) sample.payload = hashed(root.property("shownText").toString());
            else if (editor) sample.payload = hashed(editor->property("text").toString());
        }
        unit = QStringLiteral("characters");
    } else if (kind == QLatin1String("SideBarColumn") || kind == QLatin1String("TabNote")) {
        sample.role = QStringLiteral("page");
        sample.binding = identity(selected_page_model(project, page), revision);
        sample.source = identity(page_model(page_item, page), revision);
        if (kind == QLatin1String("TabNote") && root.objectName() == QLatin1String("sideBar.note.invite")) {
            sample.payload = hashed(0, root.property("text").toString().toUtf8());
            sample.payload.insert("reason", "no-groups");
            mode = QStringLiteral("empty");
            unit = QStringLiteral("items");
        } else if (kind == QLatin1String("SideBarColumn")) {
            sample.payload = hashed(shown_controls(root));
            unit = QStringLiteral("controls");
        }
    } else if (kind == QLatin1String("StructureView")) {
        sample.role = QStringLiteral("structure");
        const auto* selected = project.currentStructure();
        sample.binding = identity(selected, selected ? selected->traceSceneRevision() : 0);
        const auto* controller = attached<StructureViewController>(&root, "controller");
        if (controller) {
            sample.source = identity(controller->traceTabStructure(), controller->traceTabRevision());
            sample.payload = consumed ? controller->traceTabBuffer() : controller->traceTabUpload();
        }
        unit = QStringLiteral("atoms");
    } else if (kind == QLatin1String("PatternChart") || kind == QLatin1String("MeasCalcChart")) {
        sample.role = QStringLiteral("calculated");
        stage = QStringLiteral("calculated");
        sample.binding = calculated(project.currentExperiment());
        if (kind == QLatin1String("PatternChart")) {
            const auto* controller = root.findChild<PatternChartController*>();
            if (controller && !controller->traceTabUpload().isEmpty()) {
                sample.source = identity(controller->traceTabExperiment(), controller->traceSourceGeneration());
                sample.payload = consumed ? controller->traceTabBuffer() : controller->traceTabUpload();
            }
        } else {
            sample.source = calculated(attached<ExperimentViewModel>(&root, "registered"));
            sample.payload = meas_calc_payload(root, consumed);
        }
        unit = QStringLiteral("points");
    } else if (kind == QLatin1String("CorrelationChart")) {
        sample.role = QStringLiteral("fitted");
        stage = QStringLiteral("fitted");
        if (!consumed) sample.binding = fitted_correlations(project);
        auto* model = attached<CorrelationViewModel>(&root, "correlations");
        if (model) {
            sample.source = model->traceSource();
            if (consumed) {
                QStringList labels;
                for (const auto& label : read_value(root, "labels").toList()) labels.append(label.toString());
                QList<qreal> values;
                for (const auto& value : read_value(root, "values").toList()) values.append(value.toDouble());
                sample.payload = CorrelationViewModel::tracePayload(labels, values);
            } else {
                sample.payload = model->traceAcceptedPayload();
            }
        }
        unit = QStringLiteral("matrix-cells");
    } else if (kind == QLatin1String("ScanViewChart")) {
        sample.role = QStringLiteral("scan");
        if (const auto* session = project.scanSession(); !consumed && session)
            sample.binding = ScanViewModel::traceSource(session->datasets());
        const auto* layer = root.findChild<ScanLayer*>();
        if (layer) {
            sample.source = layer->traceSource();
            sample.payload = consumed ? layer->traceConsumedPayload() : layer->traceAcceptedPayload();
        }
        unit = QStringLiteral("datasets");
    } else if (kind == QLatin1String("EvolutionChart")) {
        sample.role = QStringLiteral("scan-fitted");
        stage = QStringLiteral("fitted");
        if (const auto* session = project.scanSession(); !consumed && session)
            sample.binding = EvolutionViewModel::traceSource(session->index());
        const auto* model = attached<EvolutionViewModel>(&root, "evolution");
        if (model) {
            sample.source = model->traceSource();
            sample.payload = consumed ? model->traceConsumedPayload() : model->traceAcceptedPayload();
        }
        unit = QStringLiteral("points");
    }
    if (!sample.source.isEmpty()) {
        sample.source.insert("input", input);
        sample.source.insert("stage", stage);
    }
    if (!sample.payload.isEmpty() && !unit.isEmpty()) {
        sample.payload.insert("kind", kind);
        sample.payload.insert("mode", mode);
        sample.payload.insert("unit", unit);
        if (consumed) add_geometry(sample.payload, root);
    }
    return sample;
}

}  // namespace edi_app

#endif
