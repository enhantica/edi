// SPDX-License-Identifier: BSD-3-Clause
#include "demo_driver.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJSEngine>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLocale>
#include <QMap>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include "edi/io.hpp"
#include "edi/categories.hpp"
#include "item_locator.hpp"
#include <QUrl>
#include <functional>
#include <utility>

#include "app_build_info.hpp"
#include "assistant_view_model.hpp"
#include "edi/version.hpp"
#include "fit_view_model.hpp"
#include "project_view_model.hpp"
#include "load_wait.hpp"
#include "option_list_model.hpp"
#include "session.hpp"

namespace edi_app {
namespace {
bool contains_home_path(const QString& text) {
    static const QRegularExpression path(
        R"((?<![\w./\\-])(?:file:/+)?(?:[/\\]+(?:home|users|root)(?:[/\\]|$)|~[/\\]))",
        QRegularExpression::CaseInsensitiveOption);
    return path.match(text).hasMatch();
}

QString digest(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    return hash.addData(&file) ? QString::fromLatin1(hash.result().toHex()) : QString();
}

QJsonArray rect_json(const QRectF& rect) {
    return {rect.x(), rect.y(), rect.width(), rect.height()};
}

Session* session_for(QQuickWindow& window) {
    auto* engine = qmlEngine(window.contentItem());
    return engine ? engine->singletonInstance<Session*>("edi.app", "Session") : nullptr;
}

}  // namespace

QString DemoDriver::documentationText(QString text) const {
    for (const auto& [directory, name] : {std::pair{output_dir_.absolutePath(), QStringLiteral("capture-output")},
                                         std::pair{loaded_files_.path(), QStringLiteral("capture-projects")}}) {
        if (directory.isEmpty()) continue;
        text.replace(directory, name);
        text.replace(QDir::toNativeSeparators(directory), name);
    }
    return text;
}

bool DemoDriver::writeDocumentationJson(const QString& filename, const QJsonObject& value) const {
    bool safe = true;
    const auto public_value = [&](const auto& visit, QJsonValue node) -> QJsonValue {
        if (node.isString()) {
            const auto text = documentationText(node.toString());
            safe = safe && !contains_home_path(text);
            return text;
        }
        if (node.isArray()) {
            auto array = node.toArray();
            for (auto item = array.begin(); item != array.end(); ++item) *item = visit(visit, *item);
            return array;
        }
        if (node.isObject()) {
            auto object = node.toObject();
            for (auto item = object.begin(); item != object.end(); ++item) {
                safe = safe && !contains_home_path(item.key());
                item.value() = visit(visit, item.value());
            }
            return object;
        }
        return node;
    };
    const auto public_object = public_value(public_value, value).toObject();
    if (!safe) return false;
    QSaveFile file(output_dir_.filePath(filename));
    const auto bytes = QJsonDocument(public_object).toJson(QJsonDocument::Indented);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

bool DemoDriver::loadScript(const QString& path, bool documentation, QString* error) {
    const auto refuse = [error](const QString& why) { if (error) *error = why; return false; };
    if (!output_dir_.entryList({"*.png", "*.webp", "manifest.json"}, QDir::Files).isEmpty())
        return refuse("output contains an earlier capture; choose an empty directory");
    QJSEngine engine;
    QFile script(path);
    if (!script.open(QIODevice::ReadOnly)) return refuse("cannot open script " + path);
    const auto bytes = script.readAll();
    const auto source = QString::fromUtf8(bytes);
    if (documentation && contains_home_path(source)) return refuse("documentation script contains a personal path");
    const auto declaration = engine.evaluate(source, path);
    if (declaration.isError()) return refuse("capture script: " + declaration.toString());
    if (declaration.property("schema").toInt() != 2 || !declaration.property("build").isCallable())
        return refuse("capture script requires schema 2 and a build(capture) function");
    auto context = engine.newObject();
    if (documentation && !prepareDocumentationInputs(declaration, context, engine, error)) return false;

    const auto step_values = declaration.property("build").call({context});
    if (step_values.isError()) return refuse("documentation plan: " + step_values.toString());
    if (!step_values.isArray() || step_values.property("length").toInt() == 0)
        return refuse("build(capture) must return a nonempty steps array");
    const auto entries = QJsonArray::fromVariantList(step_values.toVariant().toList());
    std::vector<Step> loaded;
    QSet<QString> names;
    const QRegularExpression safe_name("^[a-z0-9][a-z0-9_-]*$");
    for (const auto& entry : entries) {
        if (!entry.isObject()) return refuse("a documentation step is not an object");
        const auto object = entry.toObject();
        Step step;
        step.image = object.value("id").toString();
        step.description = object.value("description").toString();
        step.page = object.value("page").toString();
        step.sidebar = object.value("sidebar").toString();
        step.capture = object.value("capture").toBool(true);
        step.fit_phase = object.value("fitPhase").toString();
        if (!step.fit_phase.isEmpty() && (step.fit_phase != "setup" || step.page != "analysis"))
            return refuse("only Analysis setup scenes may precede fitting");
        if (!safe_name.match(step.image).hasMatch() || names.contains(step.image) || !object.value("actions").isArray())
            return refuse("documentation step ids must be unique safe filenames, with an actions array");
        names.insert(step.image);
        for (const auto& action : object.value("actions").toArray()) {
            if (!action.isString() || action.toString().isEmpty()) return refuse("invalid documentation action");
            step.actions.append(action.toString());
        }
        for (const auto& target : object.value("highlights").toArray()) {
            if (!target.isString() || target.toString().isEmpty()) return refuse("invalid highlight target");
            step.highlights.append(target.toString());
        }
        loaded.push_back(std::move(step));
    }
    if (documentation) {
        QSaveFile retained(output_dir_.filePath("walkthrough.js"));
        if (!retained.open(QIODevice::WriteOnly) || retained.write(bytes) != bytes.size() || !retained.commit())
            return refuse("cannot retain the walkthrough script");
        documentation_script_ = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        window_.resize(1480, 800);
    }
    steps_ = std::move(loaded);
    documentation_ = documentation;
    scripted_demo_ = !documentation;
    return true;
}

bool DemoDriver::prepareDocumentationInputs(const QJSValue& declaration, QJSValue& context,
                                            QJSEngine& engine, QString* error) {
    const auto refuse = [error](const QString& why) { if (error) *error = why; return false; };
    if (!loaded_files_.isValid() || !output_dir_.mkpath("inputs"))
        return refuse("cannot create the documentation workspace");
    const auto example = declaration.property("example").toString();
    const auto workflow_value = declaration.property("workflow");
    const auto workflow = workflow_value.isUndefined() ? QStringLiteral("creation") : workflow_value.toString();
    // A tutorial plan creates its project like a creation plan and loads each block itself, From web.
    if (workflow != "creation" && workflow != "reference" && workflow != "tutorial")
        return refuse("documentation workflow must be creation, reference or tutorial");
    const QRegularExpression safe_example("^[a-z0-9][a-z0-9_-]*$");
    if (!safe_example.match(example).hasMatch())
        return refuse("documentation script requires an example id");
    QFile catalogue(":/edi/examples/metadata.json");
    if (!catalogue.open(QIODevice::ReadOnly)) return refuse("cannot read the bundled example catalogue");
    const auto metadata = QJsonDocument::fromJson(catalogue.readAll()).object().value("examples").toObject().value(example).toObject();
    if (metadata.isEmpty()) return refuse("unknown documentation example: " + example);
    const auto values = metadata.value("values").toObject();
    const QString purpose = values.value("purpose").toArray().first().toString();
    documentation_simulation_ = workflow == "tutorial" && purpose == "simulation";
    if (purpose != "refinement" && !documentation_simulation_)
        return refuse("the refinement walkthrough requires an example with measured data");
    // The example's files from the source tree: the app bundles the catalogue, not the projects (ADR-0068).
    const auto base = QString::fromUtf8(EDI_CLI_PROJECTS_DIR) + "/" + example + "/project";
    const auto structures = QDir(base + "/structures").entryList({"*.edi"}, QDir::Files);
    const auto experiments = QDir(base + "/experiments").entryList({"*.edi"}, QDir::Files);
    if (structures.isEmpty() || experiments.isEmpty() ||
        (workflow == "creation" && (structures.size() != 1 || experiments.size() != 1)))
        return refuse("this walkthrough requires one structure and one experiment; adapt its import steps for a multi-block example");
    documentation_example_ = example;
    documentation_workflow_ = workflow;
    documentation_fixture_ = metadata;
    documentation_fixture_["id"] = example;
    context.setProperty("projectDirectory", loaded_files_.filePath(example));
    context.setProperty("checkpointDirectory", output_dir_.absoluteFilePath("checkpoints"));
    QStringList samples;
    for (const auto& sample : metadata.value("samples").toArray()) samples.append(sample.toString());
    context.setProperty("name", example.left(30));
    context.setProperty("title", samples.join(" + ") + " - " + metadata.value("origin").toString());
    context.setProperty("description", metadata.value("detail").toString());
    context.setProperty("fixture", engine.toScriptValue(metadata.toVariantMap()));
    const QMap<QString, QString> selected{{"structure", "structures/" + structures.first()},
                                        {"experiment", "experiments/" + experiments.first()}};
    std::function<bool(const QString&)> copy_inputs = [&](const QString& relative) {
        const QDir directory(base + "/" + relative);
        for (const auto& entry : directory.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            const auto name = relative.isEmpty() ? entry.fileName() : relative + "/" + entry.fileName();
            if (name == "project.edi") continue;
            if (entry.isDir()) { if (!copy_inputs(name)) return false; continue; }
            const auto filename = "inputs/" + name;
            const auto target = output_dir_.absoluteFilePath(filename);
            if (!output_dir_.mkpath(QFileInfo(filename).path())) return false;
            QFile input(base + "/" + name), output(target);
            if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly | QIODevice::Truncate)) return false;
            const auto content = input.readAll();
            if (output.write(content) != content.size() || !output.flush()) return false;
            output.close();
            const QJsonObject artifact{{"file", filename}, {"sha256", digest(target)}};
            const auto part = selected.key(name);
            if (part.isEmpty()) documentation_dependencies_.append(artifact);
            else {
                documentation_inputs_[part] = artifact;
                context.setProperty(part + "File", target);
                context.setProperty(part + "FileName", QFileInfo(name).fileName());
            }
        }
        return true;
    };
    if (!copy_inputs({})) return refuse("cannot copy the separate example inputs and their data dependencies");
    if (declaration.property("inputs").toString() == "cif-and-data") {
        try {
            const auto structure_path = context.property("structureFile").toString();
            const auto experiment_path = context.property("experimentFile").toString();
            auto model = edi::empty_project("documentation-inputs", "");
            model.structures.push_back(edi::load_structure_file(structure_path.toStdString()));
            model.experiments.push_back(edi::load_experiment_file(experiment_path.toStdString()));
            auto& experiment = *model.experiments.front();
            if (!experiment.data || !experiment.data->two_theta.get() ||
                !experiment.instrument.setup_wavelength)
                return refuse("CIF/data teaching currently requires a constant-wavelength powder example");
            const auto cif = QString::fromStdString(edi::cif_report_text(model));
            const auto block = "data_" + QFileInfo(structure_path).completeBaseName();
            const auto begin = cif.indexOf(block + "\n");
            if (begin < 0) return refuse("cannot identify the structure block in its CIF export");
            const auto end = cif.indexOf("\ndata_", begin + block.size());
            const auto filename = "inputs/structures/" + QFileInfo(structure_path).completeBaseName() + ".cif";
            QFile output(output_dir_.filePath(filename));
            const auto content = (cif.mid(begin, end < 0 ? -1 : end - begin).trimmed() + "\n").toUtf8();
            if (!output.open(QIODevice::WriteOnly) || output.write(content) != content.size())
                return refuse("cannot write the tutorial CIF");
            output.close();
            documentation_dependencies_.append(documentation_inputs_["structure"]);
            documentation_inputs_["structure"] = QJsonObject{{"file", filename}, {"sha256", digest(output.fileName())}};
            context.setProperty("structureFile", output.fileName());
            context.setProperty("structureFileName", QFileInfo(filename).fileName());
            const auto data_name = "inputs/" + QFileInfo(experiment_path).completeBaseName() + ".xye";
            QFile data_output(output_dir_.filePath(data_name));
            if (!data_output.open(QIODevice::WriteOnly)) return refuse("cannot write the measured data file");
            QTextStream stream(&data_output);
            stream << "# 2theta(deg) intensity standard_uncertainty\n";
            const auto& x = *experiment.data->two_theta.get();
            const auto& y = experiment.data->intensity_meas.get();
            const auto& sigma = experiment.data->intensity_meas_su.get();
            if (x.size() != y.size() || x.size() != sigma.size()) return refuse("measured data columns differ in length");
            // The shortest digits that read back to the same number: the app shows positions as the file writes them.
            const auto shortest = [](double value) { return QString::number(value, 'f', QLocale::FloatingPointShortest); };
            for (std::size_t row = 0; row < x.size(); ++row)
                stream << shortest(x[row]) << ' ' << shortest(y[row]) << ' ' << shortest(sigma[row]) << '\n';
            stream.flush();
            if (stream.status() != QTextStream::Ok) return refuse("cannot flush measured data");
            data_output.close();
            documentation_inputs_["data"] = QJsonObject{{"file", data_name}, {"sha256", digest(data_output.fileName())}};
            context.setProperty("dataFile", data_output.fileName());
            context.setProperty("dataFileName", QFileInfo(data_name).fileName());
            context.setProperty("wavelength", experiment.instrument.setup_wavelength->value.get());
            context.setProperty("backgroundPoints", static_cast<int>(experiment.background.size()));
            context.setProperty("profileType", QString::fromStdString(edi::effective_peak_type(experiment)));
            QJsonObject profile;
            for (const auto& category : edi::experiment_categories(experiment))
                if (category.id == "instrument_profile")
                    for (const auto& field : category.fields)
                        if (field.used_by_profile && field.parameter && field.name.starts_with("broad_gauss_"))
                            profile[QString::fromStdString(field.name)] = field.parameter->value.get();
            context.setProperty("profileStart", engine.toScriptValue(profile.toVariantMap()));
            QJsonArray excluded;
            for (const auto& region : experiment.excluded_regions)
                excluded.append(QJsonObject{{"start", region->first.get()}, {"end", region->second.get()}});
            context.setProperty("excludedRegions", engine.toScriptValue(excluded.toVariantList()));
        } catch (const std::exception& problem) {
            return refuse("cannot prepare CIF/data teaching inputs: " + QString::fromUtf8(problem.what()));
        }
    }
    return true;
}

bool DemoDriver::startLoad(ProjectViewModel& project, const std::function<bool()>& load) {
    QString question;
    const auto asked = QObject::connect(&project, &ProjectViewModel::oneWayAsked, this,
                                        [&question](int, const QString& name) { question = name; });
    const bool started = load();
    QObject::disconnect(asked);
    if (started || question.isEmpty()) return started;
    auto* ok = locate(question + ".ok", false);
    return ok != nullptr && QMetaObject::invokeMethod(ok, "click") && project.startedDataLoad() != 0;
}

std::optional<bool> DemoDriver::documentationAction(const QString& action) {
    if (action.startsWith("examples.open.") || action.startsWith("open-cli-project:") ||
        action.startsWith("open-project:")) {
        if (documentation_workflow_ == "reference" && action == "open-cli-project:" + documentation_example_)
            return std::nullopt;
        // A scan's datasets come with its project, so a scan tutorial opens its own example from Examples.
        if (documentation_workflow_ == "tutorial" && action == "examples.open." + documentation_example_)
            return std::nullopt;
        fail("the documentation walkthrough must create its project and import separate inputs");
        return false;
    }
    if (action.startsWith("if-enabled:")) {
        auto* item = find(action.mid(11), false);
        if (!item || !on_screen(item)) { fail("sidebar target is missing or off screen: " + action); return false; }
        documentation_skip_ = !item->isEnabled();
        return true;
    }
    if (action.startsWith("choose-token:")) {
        const auto body = action.mid(13);
        const auto split = body.indexOf('=');
        auto* item = split > 0 ? find(body.left(split), true) : nullptr;
        auto* options = item ? item->property("options").value<OptionListModel*>() : nullptr;
        const auto token = body.mid(split + 1);
        const auto index = options ? options->indexOf(token) : -1;
        if (!item || !item->isEnabled() || index < 0) {
            fail("the requested selector option is unavailable: " + action);
            return false;
        }
        // Picking an option closes the list, as a click on it would; left open, the list would take the next
        // action's click.
        const auto close_list = [item] {
            if (auto* popup = item->property("popup").value<QObject*>(); popup && popup->property("visible").toBool())
                QMetaObject::invokeMethod(popup, "close");
        };
        if (item->property("token").toString() == token) {
            close_list();
            return true;
        }
        // Chosen as the selector's own list does, through its `selected` signal: keys reach it only with focus.
        QMetaObject::invokeMethod(item, "selected", Q_ARG(QString, token));
        if (item->property("token").toString() != token) {
            fail("the selector did not retain the requested token: " + action);
            return false;
        }
        close_list();
        return true;
    }
    if (action.startsWith("fill:")) {
        const auto body = action.mid(5);
        const auto separator = body.indexOf('=');
        auto* item = separator > 0 ? find(body.left(separator), true) : nullptr;
        if (!item || !item->isEnabled() || !on_screen(item) || !click_item(item)) {
            if (item) {
                const auto bounds = item->mapRectToScene(item->boundingRect());
                std::fprintf(stderr, "capture field %s scene=(%g,%g,%g,%g)\n", qPrintable(body.left(separator)), bounds.x(), bounds.y(), bounds.width(), bounds.height());
                for (auto* parent = item->parentItem(); parent; parent = parent->parentItem())
                    if (parent->clip()) {
                        const auto clip = parent->mapRectToScene(parent->clipRect());
                        const auto parent_bounds = parent->mapRectToScene(parent->boundingRect());
                        std::fprintf(stderr, "clip %s %s rect=(%g,%g,%g,%g) bounds=(%g,%g,%g,%g)\n", parent->metaObject()->className(), qPrintable(parent->objectName()), clip.x(), clip.y(), clip.width(), clip.height(), parent_bounds.x(), parent_bounds.y(), parent_bounds.width(), parent_bounds.height());
                    }
            }
            fail("cannot edit documentation form field: " + body.left(separator) +
                 (item ? QString(" (enabled=%1, visible=%2, on-screen=%3, width=%4, height=%5)")
                     .arg(item->isEnabled()).arg(item->isVisible()).arg(on_screen(item)).arg(item->width()).arg(item->height())
                       : QString(" (missing)")));
            return false;
        }
        const auto combination = QKeySequence(QKeySequence::SelectAll)[0];
        QKeyEvent select(QEvent::KeyPress, combination.key(), combination.keyboardModifiers());
        QCoreApplication::sendEvent(&window_, &select);
        QKeyEvent release(QEvent::KeyRelease, combination.key(), combination.keyboardModifiers());
        QCoreApplication::sendEvent(&window_, &release);
        const auto text = body.mid(separator + 1);
        for (const auto character : text) {
            QKeyEvent press(QEvent::KeyPress, 0, Qt::NoModifier, QString(character));
            QCoreApplication::sendEvent(&window_, &press);
            QKeyEvent up(QEvent::KeyRelease, 0, Qt::NoModifier, QString(character));
            QCoreApplication::sendEvent(&window_, &up);
        }
        if (const auto shown = item->property("text").toString(); shown != text) {
            fail("form field did not retain the requested value: typed '" + text + "', it shows '" + shown + "'");
            return false;
        }
        return true;
    }
    const auto loaded = [this](ProjectViewModel& project, const std::function<bool()>& load) {
        return wait_for_load_question(project, startLoad(project, load)) != LoadWait::refused;
    };
    if (action.startsWith("import-data:")) {
        auto* session = session_for(window_);
        const auto file = action.mid(12);
        // The load reads off the GUI thread (edi ADR-0110): the step goes on once it has ended, as the user would, or
        // once the load's options popup is open (edi ADR-0126), which the next step answers (choose:OK).
        if (!session || !session->project() || !QFileInfo(file).isFile() ||
            !loaded(*session->project(), [&] { return session->project()->loadData(0, QUrl::fromLocalFile(file)); })) {
            fail("cannot load the tutorial measured data: " + file +
                 (session && session->project() ? ": " + session->project()->lastError() : QString()));
            return false;
        }
        return true;
    }
    // A folder's data files loaded at once into the first experiment as a scan (Load N datasets as), copied into the
    // project: `import-scan:<folder>`.
    if (action.startsWith("import-scan:")) {
        auto* session = session_for(window_);
        const QDir folder(action.mid(12));
        QList<QUrl> files;
        for (const QString& name : folder.entryList(QDir::Files, QDir::Name)) files.append(QUrl::fromLocalFile(folder.filePath(name)));
        if (!session || !session->project() || session->project()->experimentModels().isEmpty() || files.size() < 2 ||
            !loaded(*session->project(), [&] {
                return session->project()->loadDatasets(session->project()->experimentModels().front(), files, true, true);
            })) {
            fail("cannot load the scan's files from " + folder.path() +
                 (session && session->project() ? ": " + session->project()->lastError() : QString()));
            return false;
        }
        return true;
    }
    if (action.startsWith("import-structure:") || action.startsWith("import-experiment:")) {
        const bool structure = action.startsWith("import-structure:");
        const auto file = action.mid(structure ? 17 : 18);
        auto* session = session_for(window_);
        if (!session || !session->project() || !QFileInfo(file).isFile()) {
            fail("cannot import the documentation input: " + file);
            return false;
        }
        auto* project = session->project();
        const auto before = structure ? project->structureModels().size() : project->experimentModels().size();
        const bool imported = structure ? project->loadStructure(QUrl::fromLocalFile(file))
                                       : project->loadExperiments({QUrl::fromLocalFile(file)});
        const auto after = structure ? project->structureModels().size() : project->experimentModels().size();
        if (!imported || after != before + 1) { fail("documentation input import did not add one block"); return false; }
        return true;
    }
    // Files attached to the assistant's message by the same calls as its file dialog: `assistant-attach:<a>|<b>`.
    if (action.startsWith("assistant-attach:")) {
#if !EDI_APP_ASSISTANT
        fail("this build has no assistant to attach files to");
        return false;
#else
        auto* session = session_for(window_);
        auto* assistant = session ? session->assistant() : nullptr;
        QList<QUrl> urls;
        for (const auto& file : action.mid(17).split('|', Qt::SkipEmptyParts)) {
            if (!QFileInfo(file).isFile()) { fail("cannot attach the missing file " + file); return false; }
            urls.append(QUrl::fromLocalFile(file));
        }
        const auto request = assistant ? assistant->beginFileSelection() : QString();
        if (assistant == nullptr || request.isEmpty() || !assistant->addSelectedFiles(request, urls)) {
            fail("the assistant did not take the attached files");
            return false;
        }
        return true;
#endif
    }
    if (action == "close-fit-results") {
        auto* session = session_for(window_);
        auto* dialog = window_.findChild<QObject*>("fit.results");
        if (!session || !session->project() || session->project()->fit()->running() ||
            session->project()->fit()->results()->rowCount() == 0 || !dialog ||
            !dialog->property("visible").toBool() || !QMetaObject::invokeMethod(dialog, "accept")) {
            fail("the completed fit results dialog could not be closed");
            return false;
        }
        return true;
    }
    return std::nullopt;
}

bool DemoDriver::saveDocumentationFrame(const QString& path, QString* error) {
    auto& step = steps_[current_];
    const auto refuse = [error](const QString& why) { if (error) *error = why; return false; };
    // The assistant moves between pages as it works, so its steps take whichever page it left open.
    if (step.page == "auto") {
        for (const auto* page : {"home", "project", "structure", "experiment", "analysis", "report"}) {
            auto* candidate = find(QString("appBar.tab.") + page, false);
            if (candidate && candidate->property("checked").toBool()) step.page = page;
        }
    }
    auto* tab = find("appBar.tab." + step.page, false);
    if (!tab || !tab->property("checked").toBool()) return refuse("capture is on the wrong workflow page");
    auto* session = session_for(window_);
    auto* project = session ? session->project() : nullptr;
    auto* fit = project ? project->fit() : nullptr;
    auto* fit_dialog = window_.findChild<QObject*>("fit.results");
    const bool results_open = fit_dialog && fit_dialog->property("visible").toBool();
    if ((step.page == "report" || (step.page == "analysis" && step.fit_phase != "setup")) &&
        (!fit || fit->running() || (fit->results()->rowCount() == 0 && !documentation_simulation_) || results_open))
        return refuse("Analysis and Report captures require a completed fit and a closed results popup");
    bool visible_home_path = false;
    const auto collect = [this, &visible_home_path] {
        QJsonObject items;
        // A popup (a menu, a dialog) is not an item: its content item, unnamed, is found by the popup's name.
        QHash<const QQuickItem*, QString> popup_names;
        for (auto* popup : window_.findChildren<QObject*>()) {
            if (!popup->inherits("QQuickPopup") || popup->objectName().isEmpty() || !popup->property("visible").toBool())
                continue;
            if (auto* content = popup->property("contentItem").value<QQuickItem*>(); content && content->objectName().isEmpty())
                popup_names.insert(content, popup->objectName());
        }
        std::function<void(QQuickItem*)> visit = [&](QQuickItem* item) {
            if (!item->isVisible() || item->opacity() <= 0) return;
            const QRectF bounds = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            QRectF visible = bounds.intersected(QRectF(0, 0, window_.width(), window_.height()));
            for (auto* parent = item->parentItem(); parent && !visible.isEmpty(); parent = parent->parentItem()) {
                if (parent->opacity() <= 0) { visible = {}; break; }
                if (parent->clip()) visible = visible.intersected(parent->mapRectToScene(shownArea(parent, item)));
            }
            auto name = item->objectName();
            if (name.isEmpty()) name = popup_names.value(item);
            QString label;
            if (!visible.isEmpty()) {
                label = item->property("text").toString();
                if (label.isEmpty()) label = item->property("title").toString();
                visible_home_path = visible_home_path || contains_home_path(label);
            }
            if (!name.isEmpty() && !visible.isEmpty()) {
                if (items.contains(name)) {
                    items[name] = QJsonObject{{"ambiguous", true}};
                } else {
                    QJsonObject record{{"bounds", rect_json(bounds)}, {"visible_bounds", rect_json(visible)},
                        {"enabled", item->isEnabled()}, {"label", documentationText(label).left(256)}};
                    auto icon = item->property("fontIcon").toString();
                    if (icon.isEmpty()) icon = item->property("keyIcon").toString();
                    const auto group_icon = item->property("icon");
                    if (icon.isEmpty() && group_icon.metaType().id() == QMetaType::QString) icon = group_icon.toString();
                    if (!icon.isEmpty()) record["icon"] = icon;
                    const auto documentation = item->property("documentationUrl").toUrl();
                    if (!documentation.isEmpty()) record["documentation_url"] = documentation.toString();
                    if (auto* options = item->property("options").value<OptionListModel*>()) {
                        QJsonArray choices;
                        for (int row = 0; row < options->rowCount(); ++row) {
                            const auto index = options->index(row, 0);
                            choices.append(QJsonObject{{"token", options->data(index, OptionListModel::TokenRole).toString()},
                                {"label", options->data(index, OptionListModel::LabelRole).toString()}});
                        }
                        record["options"] = choices;
                        record["selected"] = item->property("token").toString();
                        record["uid"] = item->property("uid").toString();
                    }
                    items[name] = record;
                }
            }
            for (auto* child : item->childItems()) visit(child);
        };
        visit(window_.contentItem());
        return items;
    };
    const auto items = collect();
    auto frame = grab();
    if (items != collect() || frame != previous_frame_)
        return refuse("the scene changed between its settled image and layout capture");
    if (visible_home_path) return refuse("capture shows a personal path; use the neutral capture workspace");
    for (const auto& target : step.highlights) {
        if (!items.contains(target) || items.value(target).toObject().value("ambiguous").toBool())
            return refuse("required annotation target is missing or ambiguous: " + target);
    }
    QJsonArray tabs;
    for (const auto& name : {"basic", "extras", "info", "text", "tools", "settings"}) {
        auto* item = find(QString("sideBar.tab.") + name, false);
        if (item && on_screen(item))
            tabs.append(QJsonObject{{"id", QString("sideBar.tab.") + name}, {"label", item->property("text").toString()},
                                    {"enabled", item->isEnabled()}, {"checked", item->property("checked").toBool()}});
    }
    if (!step.sidebar.isEmpty()) {
        QStringList selected;
        for (const auto& entry : tabs)
            if (entry.toObject().value("checked").toBool()) selected.append(entry.toObject().value("label").toString());
        if (selected != QStringList{step.sidebar}) return refuse("capture has the wrong sidebar selection");
    }
    // A window grab can contain device pixels even when its image reports a ratio of 1.
    const auto logical_size = window_.size();
    if (frame.size() != logical_size) {
        frame = frame.scaled(logical_size, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        frame.setDevicePixelRatio(1);
    }
    if (!frame.save(path, "WEBP", 85)) return refuse("cannot save the capture image");
    QJsonObject state{{"page", step.page}, {"sidebar", step.sidebar}, {"sidebar_tabs", tabs},
        {"has_project", project != nullptr}, {"structures", project ? project->structureModels().size() : 0},
        {"experiments", project ? project->experimentModels().size() : 0},
        {"fit_running", fit && fit->running()}, {"fit_results_open", results_open},
        {"fit_result_rows", fit ? fit->results()->rowCount() : 0},
        {"fit_status", fit ? fit->status() : QString()}, {"fit_outcome", fit ? fit->outcome() : QString()},
        {"scan_total", fit ? fit->scanTotal() : 0}, {"scan_fitted", fit ? fit->scanFitted() : 0},
        {"scan_failed", fit ? fit->scanFailed() : 0}};
    const auto filename = QFileInfo(path).fileName();
    QJsonObject metadata{{"schema", 1}, {"id", step.image}, {"description", step.description},
        {"image", filename}, {"image_sha256", digest(path)},
        {"logical_size", QJsonArray{window_.width(), window_.height()}},
        {"pixel_size", QJsonArray{frame.width(), frame.height()}},
        {"source_revision", QString::fromLatin1(edi::build_commit())}, {"qt_version", qVersion()},
        {"gui_components_revision", EDI_APP_GUI_COMMIT}, {"script_sha256", documentation_script_},
        {"fit_phase", step.fit_phase}, {"state", state}, {"items", items}, {"highlights", QJsonArray::fromStringList(step.highlights)}};
    const auto sidecar = step.image + ".json";
    if (!writeDocumentationJson(sidecar, metadata)) return refuse("cannot save public capture metadata");
    documentation_scenes_.append(QJsonObject{{"id", step.image}, {"status", "captured"}, {"image", filename},
        {"metadata", sidecar}, {"description", step.description}, {"page", step.page}, {"sidebar", step.sidebar}});
    return saveDocumentationManifest("running") || refuse("cannot save the capture manifest");
}

bool DemoDriver::saveDocumentationManifest(const QString& status, const QString& error) {
    return writeDocumentationJson("manifest.json",
        QJsonObject{{"schema", 1}, {"status", status}, {"error", error}, {"example", documentation_example_}, {"workflow", documentation_workflow_}, {"fixture", documentation_fixture_}, {"dependencies", documentation_dependencies_},
            {"source_revision", QString::fromLatin1(edi::build_commit())},
            {"binary_sha256", digest(QCoreApplication::applicationFilePath())},
            {"gui_components_revision", EDI_APP_GUI_COMMIT}, {"script_sha256", documentation_script_},
            {"logical_size", QJsonArray{window_.width(), window_.height()}},
            {"inputs", documentation_inputs_}, {"actions", documentation_actions_}, {"scenes", documentation_scenes_}});
}
}  // namespace edi_app
