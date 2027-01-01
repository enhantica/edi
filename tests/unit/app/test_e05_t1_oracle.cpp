//  test-only introspection and CLI fixture loading. Never linked into the app host.
#include "../../fixtures/projects/example_roots.hpp"

#include <crysta/analysis.hpp>
#include <crysta/calc_method.hpp>
#include <crysta/cell_symmetry.hpp>
#include <crysta/tokens.hpp>
#include <map>
#include <set>
#include <crysta/computed.hpp>
#include <crysta/model.hpp>
#include "edi/calculation.hpp"
#include "edi/io.hpp"
#include "edi/parameter_walk.hpp"
#include "edi/presentation.hpp"
#include "fit_view_model.hpp"
#include "project_view_model.hpp"
#include "pattern_chart_controller.hpp"
#include <algorithm>
#include <QCryptographicHash>
#include <QDirIterator>
#include <QtGraphs/QXYSeries>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QMetaMethod>
#include <QThread>
#include <QElapsedTimer>
#include <QEvent>
#include <QPointer>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QRegularExpression>
#include <memory>
#include <QVariantList>
#include <QtQml/qqml.h>
#include <QtQml/QQmlListReference>
#include <chrono>
#include <cmath>

class FitOracle final : public QObject {
    Q_OBJECT
    QList<QMetaObject::Connection> connections_;
    QVariantList progress_;
    std::vector<std::unique_ptr<QTemporaryDir>> directories_;
    bool owner_=true;
    QPointer<QObject> observed_;
    std::vector<double> delivery_ms_;
    bool forwarding_=false;
    bool presentation_=false;
    QPointer<QObject> presentationController_;
    static QString root() {return QDir(QFileInfo(QString::fromUtf8(__FILE__)).absolutePath()).absoluteFilePath("../../..");}
    static QJsonObject manifest() {
        QFile file(QDir(root()).filePath("tests/fixtures/e05_t1/cli.json"));
        if(!file.open(QIODevice::ReadOnly)) return {};
        return QJsonDocument::fromJson(file.readAll()).object();
    }
    static QString fixedProject(QString path) {
        const auto published = QString::fromUtf8(test_example_roots::archived_cli_prefix);
        if (path.startsWith(published)) path.replace(0, published.size(), QString::fromUtf8(test_example_roots::fixed));
        return path;
    }
    static QJsonObject entry(const QString& path) {
        const auto fixed = fixedProject(path);
        for(const auto& row : manifest()["cases"].toArray()) if(fixedProject(row.toObject()["path"].toString())==fixed) return row.toObject();
        QFile file(QDir(root()).filePath("tests/fixtures/e05_t1/stops.json"));
        if(file.open(QIODevice::ReadOnly)) for(const auto& row:QJsonDocument::fromJson(file.readAll()).object()["cases"].toArray())
            if(fixedProject(row.toObject()["path"].toString())==fixed) return row.toObject();
        return {};
    }
    static bool near(double a,double b,double absolute=5e-10) {return std::abs(a-b)<=std::max(absolute,5e-9*std::abs(b));}
   public:
    using QObject::QObject;
    Q_INVOKABLE QVariantList cases() const {
        QVariantList output;
        for(const auto& v : manifest()["cases"].toArray()) {
            const auto row=v.toObject();
            output.append(QVariantMap{{"tag",row["id"].toString()},{"path",row["path"].toString()},{"mode",row["mode"].toString()}});
        }
        return output;
    }
    Q_INVOKABLE QVariantMap refusalCase() const {
        QFile file(QDir(root()).filePath("tests/fixtures/e05_t1/refusal.json"));
        if(!file.open(QIODevice::ReadOnly)) return {};
        return QJsonDocument::fromJson(file.readAll()).object().toVariantMap();
    }
    Q_INVOKABLE QVariantList stopCases() const {
        QFile file(QDir(root()).filePath("tests/fixtures/e05_t1/stops.json"));
        if(!file.open(QIODevice::ReadOnly)) return {};
        QVariantList output;
        for(const auto& v:QJsonDocument::fromJson(file.readAll()).object()["cases"].toArray()) {
            const auto row=v.toObject();
            output.append(QVariantMap{{"tag",row["id"].toString()},{"path",row["path"].toString()}});
        }
        return output;
    }
    Q_INVOKABLE QVariantMap expected(const QString& path) const {
        const auto capture = entry(path);
        auto result = capture["record"].toObject().toVariantMap();
        result["minimizer"] = capture["minimizer"].toString();
        if (capture.contains("saved_agreement")) {
            result["savedAgreement"] = capture["saved_agreement"].toObject().toVariantMap();
        }
        return result;
    }
    Q_INVOKABLE bool fitSettled(QObject* object) const {
        const auto* fit = qobject_cast<edi_app::FitViewModel*>(object);
        return fit != nullptr && !fit->running() && !fit->finishing();
    }
    Q_INVOKABLE QObject* controller(QObject* chart) const {
        return chart ? chart->findChild<edi_app::PatternChartController*>() : nullptr;
    }
    Q_INVOKABLE bool inputsMatchCli(const QString& path) const {
        const auto hashes=entry(path)["inputs_sha256"].toObject(); if(hashes.empty()) return false;
        const QDir directory(QDir(root()).filePath(fixedProject(path))); int count=0;
        QDirIterator files(directory.path(),QDir::Files,QDirIterator::Subdirectories);
        while(files.hasNext()) {
            QFile file(files.next());const auto name=directory.relativeFilePath(file.fileName());
            if(!hashes.contains(name) || !file.open(QIODevice::ReadOnly)) return false;
            const auto hash=QString::fromLatin1(QCryptographicHash::hash(file.readAll(),QCryptographicHash::Sha256).toHex());
            if(hash!=hashes[name].toString()) return false;
            ++count;
        }
        return count==hashes.size();
    }
    Q_INVOKABLE bool chartFresh(QObject* chart,QObject* project) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(project);
        auto* controller=chart ? chart->findChild<edi_app::PatternChartController*>() : nullptr;
        if(!vm || !controller) return false;
        auto* series=controller->property("calculatedSeries").value<QXYSeries*>();
        if(!series || series->count()==0) return false;
        auto copy=edi::snapshot_for_work(vm->project()).project;copy.calculate();
        const auto reference=edi::capture_pattern(copy,static_cast<std::size_t>(vm->currentExperimentIndex()));
        if(!reference.x || !reference.calc) return false;
        for(const auto& point:series->points()) {
            if(std::isnan(point.x()) && std::isnan(point.y())) continue;
            const auto at=std::find(reference.x->begin(),reference.x->end(),point.x());
            if(at==reference.x->end() || !near(point.y(),(*reference.calc)[static_cast<std::size_t>(at-reference.x->begin())])) return false;
        }
        return true;
    }
    Q_INVOKABLE bool pointsEqualInstant(QObject* chart,QObject* project,double left,double right) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(project);
        auto* controller=chart ? chart->findChild<edi_app::PatternChartController*>() : nullptr;
        if(!vm || !controller) return false;
        const auto source=edi::capture_pattern(vm->project(),static_cast<std::size_t>(vm->currentExperimentIndex()));
        edi::PatternView view;view.x_min=left;view.x_max=right;
        view.columns=edi::pixel_columns(controller->property("plotWidth").toDouble(),controller->property("devicePixelRatio").toDouble());
        // Regression comparison to the prior instant path, not a fit correctness oracle.
        const auto instant=edi::present_pattern(source,view);
        std::map<QString, QXYSeries*> actual_series;
        for (auto* item : chart->findChildren<QObject*>()) {
            QQmlListReference list(item, "seriesList");
            if (!list.isValid()) continue;
            for (qsizetype i = 0; i < list.count(); ++i) {
                auto* series = qobject_cast<QXYSeries*>(list.at(i));
                if (series) actual_series[series->objectName()] = series;
            }
        }
        const auto same_points = [](QXYSeries* actual, const QList<QPointF>& expected) {
            if (!actual) return false;
            // Empty uploads retain exactly one undrawable point (edi ADR-0017 §15).
            if (expected.isEmpty())
                return actual->count() == 1 && std::isnan(actual->at(0).x()) && std::isnan(actual->at(0).y());
            if (actual->count() != expected.size()) return false;
            for (qsizetype i = 0; i < expected.size(); ++i) {
                const auto a = actual->at(i), b = expected[i];
                if (std::isnan(a.x()) && std::isnan(b.x()) && std::isnan(a.y()) && std::isnan(b.y())) continue;
                if (a != b) return false;
            }
            return true;
        };
        std::map<QString, QList<QPointF>> ticks;
        for (qsizetype place = 0; place < controller->property("braggColors").toList().size(); ++place)
            ticks["chart.series.bragg." + QString::number(place)] = {};
        for (const auto& reference : instant.series) {
            QList<QPointF> expected;
            for (const auto& point : reference.points) expected.append(QPointF(point.x, point.y));
            if (reference.kind == edi::SeriesKind::BraggTicks) {
                const auto name = "chart.series." + QString::fromStdString(reference.style);
                if (!ticks.contains(name)) return false;
                ticks[name].append(expected);
            } else if (!same_points(actual_series["chart.series." + QString::fromStdString(reference.id)], expected)) {
                return false;
            }
        }
        for (const auto& [name, expected] : ticks)
            if (!same_points(actual_series[name], expected)) return false;
        return true;
    }
    Q_INVOKABLE QVariantMap instantFittedY(QObject* object,double left,double right) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object);if(!vm) return {};
        edi::PatternView view;view.x_min=left;view.x_max=right;
        const auto source=edi::capture_pattern(vm->project(),static_cast<std::size_t>(vm->currentExperimentIndex()));
        const auto instant=edi::present_pattern(source,view);
        double low=instant.y_main.min,high=instant.y_main.max;
        if(!(high>low)) high=low+1.0;
        // Regression pin: prior instant chart's ADR-0017 auto-range adds one tenth at each end.
        const double padding=.1*(high-low);
        return {{"min",low-padding},{"max",high+padding}};
    }
    Q_INVOKABLE bool tableEqualsCli(QObject* object,const QString& path) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object); if(!vm) return false;
        auto copy=edi::snapshot_for_work(vm->project()).project;
        const auto ordered=copy.parameters();
        const auto expected=entry(path)["parameters"].toArray();
        if(expected.empty() || static_cast<std::size_t>(expected.size())!=ordered.size()) return false;
        const auto fields=edi::parameter_entries(copy);
        auto* table=vm->parameters();
        int checked=0;
        for(int row=0;row<table->rowCount();++row) {
            const auto key=table->get(row,"path").toString().toStdString();
            const auto field=std::find_if(fields.begin(),fields.end(),[&](const auto& f){return f.path==key;});
            const auto at=field==fields.end() ? ordered.end() : std::find(ordered.begin(),ordered.end(),field->parameter);
            if(at==ordered.end()) {
                // The table also lists numbers no fit takes, such as a background point's position.
                if(table->get(row,"free").toBool() || table->get(row,"hasUncertainty").toBool()) return false;
                continue;
            }
            const auto value=expected[static_cast<int>(at-ordered.begin())].toObject();
            const double absolute = field->category == "microstructure_strain_coefficient" ? 2e-21 : 5e-10;
            if(!near(table->get(row,"value").toDouble(),value["value"].toDouble(),absolute)) return false;
            const bool has=!value["uncertainty"].isNull();
            if(table->get(row,"hasUncertainty").toBool()!=has) return false;
            if(has && !near(table->get(row,"uncertainty").toDouble(),value["uncertainty"].toDouble(),absolute)) return false;
            if(table->get(row,"free").toBool()!=value["free"].toBool()) return false;
            ++checked;
        }
        return checked>0;
    }
    // The command line's fitted values, in the order of the fitted project: a fit can add values, such as extracted
    // intensities, to those its input holds.
    Q_INVOKABLE QVariantList fittedRangeRows(QObject* object,const QString& path) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object);if(!vm) return {};
        auto input=edi::snapshot_for_work(vm->project()).project;
        const auto ordered=input.parameters();
        const auto fields=edi::parameter_entries(input);
        const auto expected=entry(path)["parameters"].toArray();
        if(expected.size()!=static_cast<int>(ordered.size())) return {};
        // ADR-0019: the table contains independent symmetry parameters. The reference
        // comes directly from crysta's public maps, outside edi's marks/table model.
        const auto external=crysta::load_project(QDir(root()).filePath(fixedProject(path)).toStdString());
        std::map<std::pair<std::string,std::string>,bool> independent;
        for (const auto& structure : external.structures) {
            const auto freedom=crysta::cell_freedom(structure.space_group);
            const char* cell_names[]={"length_a","length_b","length_c","angle_alpha","angle_beta","angle_gamma"};
            for(std::size_t axis=0;axis<6;++axis)
                independent[{structure.name.value(),cell_names[axis]}]=freedom.is_independent(axis);
            const auto constraints=structure.positional_constraints();
            for(const auto& [site,position]:constraints.sites()) {
                std::set<std::size_t> seen;
                const char* axis_names[]={"fract_x","fract_y","fract_z"};
                for(std::size_t axis=0;axis<3;++axis)
                    independent[{structure.name.value(),site+"."+axis_names[axis]}]=
                        position.axis_is_basic(axis) && seen.insert(position.axis_basic_index(axis)).second;
            }
        }
        // ADR-0114: the table leaves out what the method of a structure does not use: with Le Bail or Pawley its atoms
        // and the scale of its links. Read from crysta's project, structure by structure.
        std::set<std::string> extracted;
        for (const auto& structure : external.structures)
            if(crysta::extracts_intensities(crysta::calc_method_of(structure))) extracted.insert(structure.name.value());
        const auto unused=[&](const auto& field) {
            const QString path=QString::fromStdString(field.path);
            if(path.contains(QStringLiteral(".atom_sites["))) return extracted.contains(field.block_name);
            return path.contains(QStringLiteral(".linked_structures[")) && field.name=="scale" && extracted.contains(field.row_label);
        };
        QVariantList rows;
        for(const auto& field:fields) {
            const auto at=std::find(ordered.begin(),ordered.end(),field.parameter);
            if(at==ordered.end()) return {};
            const auto fixture=expected[static_cast<int>(at-ordered.begin())].toObject();
            if(!fixture["free"].toBool()) continue;
            if(!field.parameter->spec) return {};
            const double value=fixture["value"].toDouble();
            const auto range=field.parameter->spec->range;
            const auto key=std::make_pair(field.block_name,
                field.row_label.empty()?field.name:field.row_label+"."+field.name);
            const auto found=independent.find(key);
            rows.append(QVariantMap{{"path",QString::fromStdString(field.path)},
                {"value",value},{"outside",value<range.min || value>range.max},
                {"unused",unused(field)},
                {"independent",found==independent.end() || found->second}});
        }
        return rows;
    }
    // Every parameter of the fitted project at once: each call copies the whole project, seconds for one with several banks.
    Q_INVOKABLE QVariantMap rawParameters(QObject* object) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object);if(!vm) return {};
        auto copy=edi::snapshot_for_work(vm->project()).project;
        QVariantMap values;
        for(const auto& field:edi::parameter_entries(copy))
            values.insert(QString::fromStdString(field.path),
                QVariantMap{{"value",field.parameter->value.get()},{"independent",field.refinable}});
        return values;
    }
    Q_INVOKABLE QString bytes(QObject* object) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object); if(!vm) return {};
        QString output;
        for(const auto& [path,value] : edi::project_edi_files(vm->project())) output+=QString::fromStdString(path)+"\n"+QString::fromStdString(value)+"\n";
        return output;
    }
    Q_INVOKABLE QVariantList modelValues(QObject* object) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object);if(!vm) return {};
        auto copy=edi::snapshot_for_work(vm->project()).project;QVariantList values;
        for(const auto* parameter:copy.parameters()) values.append(QVariantMap{{"value",static_cast<double>(parameter->value)},{"free",static_cast<bool>(parameter->free)},{"uncertainty",parameter->uncertainty.get().number().value_or(-1)}});
        return values;
    }
    Q_INVOKABLE bool freshCalculated(QObject* object) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object); if(!vm) return false;
        auto copy=edi::snapshot_for_work(vm->project()).project; copy.calculate();
        for(std::size_t bank=0;bank<copy.experiments.size();++bank) {
            const auto live=edi::capture_pattern(vm->project(),bank),fresh=edi::capture_pattern(copy,bank);
            if(copy.experiments[bank]->reflections.has_value()) {  // a single crystal has reflections, no pattern
                if(!live.current || !live.refln_calc || !fresh.refln_calc || live.refln_calc->size()!=fresh.refln_calc->size()) return false;
                for(std::size_t i=0;i<live.refln_calc->size();++i) if(!near((*live.refln_calc)[i],(*fresh.refln_calc)[i])) return false;
                continue;
            }
            if(!live.current || !live.calc || !fresh.calc || live.calc->size()!=fresh.calc->size()) return false;
            for(std::size_t i=0;i<live.calc->size();++i) if(!near((*live.calc)[i],(*fresh.calc)[i]) && !(std::isnan((*live.calc)[i]) && std::isnan((*fresh.calc)[i]))) return false;
        }
        return true;
    }
    // Whether a structure's intensities are extracted (Pawley or Le Bail), not calculated from its atoms.
    Q_INVOKABLE bool extracting(QObject* object) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object); if(!vm) return false;
        const auto files=edi::project_edi_files(vm->project());
        return std::any_of(files.begin(),files.end(),[](const auto& file) {
            static const QRegularExpression method(QStringLiteral("(?m)^_structure\\.calc_method\\s+(pawley|le_bail)\\b"));
            return QString::fromStdString(file.second).contains(method);
        });
    }
    // A single crystal's calculated intensities, calculated again; empty for a powder.
    Q_INVOKABLE QVariantList freshIntensities(QObject* object) const {
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(object); if(!vm) return {};
        auto copy=edi::snapshot_for_work(vm->project()).project; copy.calculate();
        const auto fresh=edi::capture_pattern(copy,static_cast<std::size_t>(vm->currentExperimentIndex()));
        QVariantList values;
        if(fresh.refln_calc) for(const double value:*fresh.refln_calc) values.append(value);
        return values;
    }
    // A private copy of a kept project: a fit records itself in the project's own folder (ADR-0026).
    Q_INVOKABLE QUrl copied(const QString& path) {
        const auto target=directory();
        const QDir source(QDir(root()).filePath(path)),folder(target.toLocalFile());
        QDirIterator files(source.path(),QDir::Files,QDirIterator::Subdirectories);
        while(files.hasNext()) {
            const auto name=source.relativeFilePath(files.next());
            if(!folder.mkpath(QFileInfo(name).path()) || !QFile::copy(source.filePath(name),folder.filePath(name))) return {};
        }
        return target;
    }
    Q_INVOKABLE QUrl directory() {
        auto dir=std::make_unique<QTemporaryDir>();
        if(!dir->isValid()) return {};
        auto url=QUrl::fromLocalFile(dir->path()+"/saved");directories_.push_back(std::move(dir));return url;
    }
    Q_INVOKABLE QVariantMap savedResult(const QUrl& directory) const {
        QFile file(QDir(directory.toLocalFile()).filePath("analysis/analysis.edi"));
        if(!file.open(QIODevice::ReadOnly)) return {};
        const auto text=QString::fromUtf8(file.readAll());QVariantMap result;
        const QRegularExpression tags(QStringLiteral("(?m)^_fit_result\\.([a-z_]+)[ \t]+([^\n]+)"));
        auto at=tags.globalMatch(text);
        while(at.hasNext()) {auto row=at.next();auto value=row.captured(2).trimmed();
            if(value.size()>1 && (value.startsWith('\"') || value.startsWith('\''))) value=value.mid(1,value.size()-2);
            result[row.captured(1)]=value;
        }
        return result;
    }
    Q_INVOKABLE bool observe(QObject* object) {
        disarm();
        if(!object) return false;
        const int signal=object->metaObject()->indexOfSignal("iterationsChanged()");
        const int slot=metaObject()->indexOfSlot("iteration()");
        if(signal<0 || slot<0) return false;
        observed_=object->parent();
        if(observed_) observed_->installEventFilter(this);
        connections_.append(connect(object,object->metaObject()->method(signal),this,metaObject()->method(slot),Qt::DirectConnection));
        return true;
    }
    Q_INVOKABLE QVariantList progress() const {return progress_;}
    Q_INVOKABLE bool ownerThread() const {return owner_;}
    Q_INVOKABLE bool observePresentation(QObject* controller) {
        disarm();presentationController_=controller;presentation_=true;QCoreApplication::instance()->installEventFilter(this);return true;
    }
    Q_INVOKABLE void disarm() {
        QCoreApplication::instance()->removeEventFilter(this);presentation_=false;presentationController_.clear();
        if(observed_) observed_->removeEventFilter(this);observed_.clear();
        for(const auto& c:connections_) disconnect(c);connections_.clear();progress_.clear();delivery_ms_.clear();owner_=true;
    }
    Q_INVOKABLE QString bankDeliveryWork(const QString& path,const QString& scenario) const {
        if(delivery_ms_.empty()) return {};
        auto values=delivery_ms_;std::sort(values.begin(),values.end());
        QJsonArray raw;for(double value:delivery_ms_) raw.append(value);
        QJsonObject stats{{"median_ms",values[(values.size()-1)/2]},
                          {"p95_ms",values[static_cast<std::size_t>(std::ceil(.95*values.size()))-1]}};
        const auto runner=qEnvironmentVariable("RUNNER_NAME");
        const auto machine=runner.isEmpty()?"hand:"+QSysInfo::machineHostName():runner;
        const auto id=entry(path)["id"].toString();
        QJsonObject table{{"schema",1},{"machine",machine},{"commit",qEnvironmentVariable("EDI_TEST_COMMIT",qEnvironmentVariable("GITHUB_SHA"))},
                          {"delivery_samples_ms",raw},
                          {"rows",QJsonArray{QJsonObject{{"dataset",scenario+":"+id},{"scenario","S3"},{"presentation",stats}}}}};
        const auto folder=QDir(root()).filePath("build/delivery-latency");QDir().mkpath(folder);
        const auto output=folder+"/"+scenario+"-"+id+".json";QFile file(output);
        if(!file.open(QIODevice::WriteOnly)) return {};
        file.write(QJsonDocument(table).toJson());return output;
    }
   protected:
    bool eventFilter(QObject* receiver,QEvent* event) override {
        if((!presentation_ && receiver!=observed_) || forwarding_ ||
           (event->type()!=QEvent::MetaCall && !(presentation_ && event->type()==QEvent::Timer))) return false;
        QVariantList before;
        if(presentationController_) for(const char* name:{"revision","xMin","xMax","yMin","yMax"}) before.append(presentationController_->property(name));
        forwarding_=true;QElapsedTimer timer;timer.start();
        QCoreApplication::sendEvent(receiver,event);
        const double elapsed=static_cast<double>(timer.nsecsElapsed())/1e6;
        bool changed=!presentation_;
        if(presentationController_) {
            int i=0;
            for(const char* name:{"revision","xMin","xMax","yMin","yMax"})
                changed=changed || before[i++]!=presentationController_->property(name);
        }
        if(changed) delivery_ms_.push_back(elapsed);
        forwarding_=false;return true;
    }
   public:
    Q_INVOKABLE QVariantMap hoverReference(QObject* object,QObject* project,int pane) const {
        auto* controller=qobject_cast<edi_app::PatternChartController*>(object);
        if(!controller || !controller->experiment()) return {};
        auto* vm=qobject_cast<edi_app::ProjectViewModel*>(project); if(!vm) return {};
        auto reference=crysta::load_project(vm->project().path);
        crysta::calculate_project(reference);
        const auto& experiment=reference.experiment();
        const auto& categories=crysta::current(reference,experiment);
        if(pane==1) {
            const auto& ticks=categories.refln(); if(ticks.size()==0) return {};
            return {{"x",ticks.position[0]},{"name",QString::fromStdString(ticks.structure_id[0])},
                    {"hkl",QString("Miller indices: (%1 %2 %3)").arg(ticks.index_h[0]).arg(ticks.index_k[0]).arg(ticks.index_l[0])},
                    {"y",.5}};
        }
        const auto residual=crysta::residual(experiment);
        for(std::size_t i=0;i<experiment.data->grid.size();++i) if(std::isfinite(categories.data().intensity_calc[i]) && residual[i]!=0)
            return {{"x",experiment.data->grid[i]},{"meas",experiment.data->intensity[i]},
                    {"calc",categories.data().intensity_calc[i]},{"bkg",categories.data().intensity_bkg[i]},
                    {"resid",residual[i]},{"y",experiment.data->intensity[i]}};
        return {};
    }
   private slots:
    void iteration() {
        auto* project=sender();
        owner_=owner_ && QThread::currentThread()==QCoreApplication::instance()->thread();
        progress_.append(project->property("iterations").toInt());
    }
};
static void registerFitOracle() {
    qmlRegisterSingletonType<FitOracle>("EdiFitReference",1,0,"FitOracle",[](QQmlEngine*,QJSEngine*)->QObject*{return new FitOracle;});
}
Q_COREAPP_STARTUP_FUNCTION(registerFitOracle)
#include "test_e05_t1_oracle.moc"
