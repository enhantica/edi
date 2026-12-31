// SPDX-License-Identifier: BSD-3-Clause
#if __has_include("../../../../app/src/neutral_formats.hpp")
#include "../../../../app/src/neutral_formats.hpp"
#endif
#include <QDir>
#include <QFile>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QSettings>
#include <QtQml/qqmlextensionplugin.h>
#include "../../../../app/tests/assistant_test_settings.hpp"
Q_IMPORT_QML_PLUGIN(edi_appPlugin)
#include <QTemporaryDir>
#include <QUrl>
#include <QtTest/QtTest>
#include "edi/io.hpp"
#include "project_view_model.hpp"
#include "session.hpp"
#include "fit_view_model.hpp"
#include "engine_setup.hpp"

namespace edi_app {
class TrialLockTests : public QObject {
    Q_OBJECT
    static edi::Project initial() {
        edi::Project p;
        p.structures.clear();
        p.experiments.clear();
        p.metadata.name = "reference";
        edi::Structure s;
        s.name = "reference_cell";
        s.space_group.name_h_m = "P 1";
        s.cell.length_a.value = 3.625;
        p.structures.push_back(s);
        return p;
    }
    static void begin(ProjectViewModel& p) {
        auto* f = p.fit();
        f->accepted_fit_ = std::make_shared<const edi::Project>(*p.assistantProject());
        f->markCandidate(41);
        f->setAssistantBusy(true);
    }
private slots:
    void initTestCase() {
#if __has_include("../../../../app/src/neutral_formats.hpp")
        use_neutral_formats();
#endif
        use_fresh_settings();
    }
    void freshAssistantTestsUseTheRequestedModelAndKeepExplicitChoices() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        test::assistant_defaults();
        QSettings settings(settings_file_path(), QSettings::IniFormat);
        const QString key = QStringLiteral("Assistant/Providers/chatgpt/selection");
        QVERIFY2(settings.value(key).toStringList() == QStringList({"gpt-6-luna", "medium"}),
                 "Fresh assistant test settings must select GPT-6-Luna at medium effort");
        settings.setValue(key, QStringList({"explicit-model", "high"}));
        settings.sync();
        test::assistant_defaults();
        settings.sync();
        QVERIFY2(settings.value(key).toStringList() == QStringList({"explicit-model", "high"}),
                 "Test defaults must preserve an explicitly selected model and effort");
    }
    void downloadLinkUsesTheAboutLinkStyleInBothThemes() {
        QQmlApplicationEngine engine;
        configure_engine(engine);
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import EasyApplication.Gui.Style as Style
            import edi.app
            Item {
                // About uses IconLink for its third-party licence link.
                IconLink {
                    objectName: "aboutReference"
                    text: "Third-party licences"
                    fontIcon: "ed:open-licence-information"
                }
                AssistantDownloadLink { objectName: "downloadSubject" }
                function theme(dark) {
                    Style.Colors.theme = dark ? Style.Colors.DarkTheme : Style.Colors.LightTheme;
                }
            }
        )", QUrl());
        QScopedPointer<QObject> root(component.create());
        QVERIFY2(root, qPrintable(QStringLiteral("The link reference components must instantiate: ") + component.errorString()));
        auto* reference = root->findChild<QObject*>("aboutReference");
        auto* subject = root->findChild<QObject*>("downloadSubject");
        QVERIFY2(reference && subject, "The About-style reference and popup link must instantiate");
        for (bool dark : {false, true}) {
            QVERIFY2(QMetaObject::invokeMethod(root.data(), "theme", Q_ARG(QVariant, dark)),
                     "The style comparison must exercise both app themes");
            QVERIFY2(reference->property("font") == subject->property("font"),
                     "The download and About links must share the theme's text font");
            // Down and hover use the same foreground role in the base Button.
            for (bool highlighted : {false, true}) {
                QVERIFY2(reference->setProperty("down", highlighted)
                             && subject->setProperty("down", highlighted),
                         "Both IconLinks must exercise the normal and highlighted foreground");
                QVariant expected;
                QVariant actual;
                QVERIFY2(QMetaObject::invokeMethod(reference, "foregroundColor", Q_RETURN_ARG(QVariant, expected))
                             && QMetaObject::invokeMethod(subject, "foregroundColor", Q_RETURN_ARG(QVariant, actual))
                             && expected.isValid() && actual.isValid() && actual == expected,
                         "The download and About links must share the theme's foreground colour");
            }
            QVERIFY2(subject->property("fontIcon").toString() == QStringLiteral("ed:external-link"),
                     "ADR-0023 gives the download page link the external-navigation glyph");
            QVERIFY2(subject->property("text").toString().contains("page"),
                     "The download link must explain that it opens a page");
        }
    }
    void observersCannotEditOrSaveDuringSettlement() {
        QTemporaryDir source;
        QVERIFY2(source.isValid(), "The accepted project needs a writable source folder");
        edi::Project model;
        model.metadata.name = "reference";
        // Project starts with default rows; this fixture owns one complete structure.
        model.structures.clear();
        model.experiments.clear();
        model.structures.push_back(edi::structure_from_edi_text(
            "data_reference_cell\n_edi.schema_version 3\n"
            "_cell.length_a 3.625\n_cell.length_b 1\n_cell.length_c 1\n"
            "_cell.angle_alpha 90\n_cell.angle_beta 90\n_cell.angle_gamma 90\n"
            "_space_group.name_h_m 'P 1'\nloop_\n"
            "_atom_site.id\n_atom_site.type_symbol\n_atom_site.fract_x\n"
            "_atom_site.fract_y\n_atom_site.fract_z\n_atom_site.wyckoff_letter\n"
            "_atom_site.occupancy\n_atom_site.adp_iso\n_atom_site.adp_type\n"
            "A Si 0 0 0 a 1 0 Biso\n",
            "independent trial-lock fixture"));
        edi::save_project(model, source.path().toStdString());
        Session session(nullptr);
        QVERIFY2(session.openProject(QUrl::fromLocalFile(source.path())), qPrintable(session.lastError()));
        QTemporaryDir ordinarySave;
        QVERIFY2(ordinarySave.isValid(), "The ordinary save control needs a writable folder");
        const QDir destination(ordinarySave.filePath("project"));
        QVERIFY2(session.saveAs(QUrl::fromLocalFile(destination.path())), qPrintable(session.lastError()));
        QVERIFY2(QFile::exists(destination.filePath("project.edi")),
                 "An ordinary Session save must publish the accepted project before the trial");
        ProjectViewModel& p = *session.project();
        const auto acceptedCell = p.assistantProject()->structures[0]->cell.length_a.value.get();
        begin(p);
        auto* f = p.fit();
        f->running_ = true;
        f->native_completion_ = [](const edi::FitReport&, bool) {};
        QTemporaryDir output;
        QVERIFY2(output.isValid(), "The refused save needs a writable destination");
        bool reached = false, edit_refused = false, save_refused = false;
        connect(f, &FitViewModel::runningChanged, this, [&] {
            if (f->running()) return;
            reached = true;
            auto& a = p.assistantProject()->structures[0]->cell.length_a;
            edit_refused = !p.applyRecordedEdit(edi::Edit::value(a, 17.125), false).applied;
            save_refused = true;
            for (const QString& destination : {output.path(), output.filePath("saved")})
                save_refused = !session.saveAs(QUrl::fromLocalFile(destination)) &&
                               !session.lastError().isEmpty() && save_refused;
        });
        f->ended(edi::FitReport{});
        QVERIFY2(reached && edit_refused && save_refused,
                 "A settlement observer must reach and be refused by both write entrances");
        QVERIFY2(p.assistantProject()->structures[0]->cell.length_a.value.get() == acceptedCell,
                 "Settlement observers must preserve the accepted cell value");
        QVERIFY2(QDir(output.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot).isEmpty(),
                 "A refused settlement save must leave no project files or directories");
    }
    void stopCannotRestoreAnotherOwner() {
        ProjectViewModel p(initial(), nullptr);
        begin(p);
        auto* f = p.fit();
        f->running_ = true;
        f->restoreAcceptedOnStop(41);
        p.assistantProject()->structures[0]->cell.length_a.value = 8.875;
        f->native_completion_ = [&](const edi::FitReport&, bool) { f->candidate_owner_ = 42; };
        f->ended(edi::FitReport{});
        QVERIFY2(p.assistantProject()->structures[0]->cell.length_a.value.get() == 8.875,
                 "A stopped trial must not restore over the successor owner's candidate");
    }
    void markerUnwindsOnExceptionAndDeletedOwner() {
        ProjectViewModel p(initial(), nullptr);
        try {
            ProjectViewModel::AssistantEditScope scope(&p, 73);
            throw std::runtime_error("fixture exit");
        } catch (const std::runtime_error&) {}
        QVERIFY2(p.assistant_edit_ == 0, "An exceptional assistant edit must release its marker");
        auto* retired = new ProjectViewModel(initial(), nullptr);
        auto scope = std::make_unique<ProjectViewModel::AssistantEditScope>(retired, 74);
        delete retired;
        scope.reset();
        QVERIFY2(p.assistant_edit_ == 0, "Retiring another owner must preserve the current marker");
    }
    void notificationCannotLendItsWriteExemption() {
        ProjectViewModel p(initial(), nullptr);
        begin(p);
        p.assistant_edit_ = 73;
        bool reached = false, refused = false;
        connect(&p, &ProjectViewModel::projectEdited, this, [&] {
            reached = true;
            refused = !p.criticalEditRefusal().isEmpty() && !p.saveRefusal(false).isEmpty();
        });
        p.notifyProjectEdited(73);
        QVERIFY2(reached && refused, "Edit observers cannot borrow the assistant's active marker");
        QVERIFY2(p.assistant_edit_ == 73, "The assistant's own continuation must keep its edit marker");
        p.assistant_edit_ = 0;
    }
    void structureViewAndReportCannotWriteDuringTrial() {
        ProjectViewModel p(initial(), nullptr);
        QTemporaryDir output;
        p.assistantProject()->path = output.path().toStdString();
        begin(p);
        const bool labels = p.structureViewOptions()->showLabels();
        p.structureViewOptions()->setShowLabels(!labels);
        QVERIFY2(p.structureViewOptions()->showLabels() == labels,
                 "Persisted Structure view changes must respect the trial lock");
        QSignalSpy failed(p.report(), &ReportViewModel::saveFailed);
        p.report()->saveReport(QStringLiteral("sans-serif"));
        QVERIFY2(failed.size() == 1 && !QDir(output.path()).exists("reports"),
                 "A report refused by trial ownership must publish no files");
    }
    void rollbackRemovesOnlyTrialReportFiles() {
        ProjectViewModel p(initial(), nullptr);
        QTemporaryDir output;
        p.assistantProject()->path = output.path().toStdString();
        begin(p);
        QDir(output.path()).mkdir("reports");
        // The trial notes each report it saves, as ReportViewModel does (ADR-0149).
        const auto saveReport = [&](const char* name) {
            const auto path = output.filePath(QStringLiteral("reports/") + QLatin1String(name));
            const QByteArray bytes("trial report");
            p.fit()->noteTrialFile(path);
            QFile report(path);
            if (!report.open(QIODevice::WriteOnly) || report.write(bytes) != bytes.size()) return QString();
            report.close();
            p.fit()->noteTrialReport(path, bytes);
            edi::ReportFile row;
            row.name = name;
            row.format = "html";
            p.assistantProject()->report_files.push_back(row);
            p.fit()->noteTrialReport(path, {}, &row);
            return path;
        };
        p.assistant_edit_ = 41;
        const auto reportPath = saveReport("trial.html");
        const auto changedPath = saveReport("changed.html");
        p.assistant_edit_ = 0;
        QVERIFY2(!reportPath.isEmpty() && !changedPath.isEmpty(), "The trial report fixtures must be created");
        QFile changed(changedPath);
        QVERIFY2(changed.open(QIODevice::Append) && changed.write(" edited") == 7,
                 "The user's later change of a trial report must be written");
        changed.close();
        QFile unrelated(output.filePath("reports/notes.txt"));
        QVERIFY2(unrelated.open(QIODevice::WriteOnly), "The unrelated file fixture must be created");
        unrelated.write("keep");
        unrelated.close();
        QVERIFY2(p.fit()->restoreAccepted(41), "The trial owner must restore the accepted project");
        QVERIFY2(!QFile::exists(reportPath), "Whole-project rollback must remove the trial's report file");
        QVERIFY2(QFile::exists(changedPath), "Rollback must keep a trial report changed since the trial saved it");
        QVERIFY2(QFile::exists(unrelated.fileName()), "Rollback must preserve unrelated report-folder files");
    }
    void interruptedSecondFitRestoresFirstRecord() {
        ProjectViewModel p(initial(), nullptr);
        p.assistantProject()->fit_result.fitting_time = 1.375;
        const auto acceptedCell = p.assistantProject()->structures[0]->cell.length_a.value.get();
        begin(p);
        auto* f = p.fit();
        p.assistantProject()->fit_result.fitting_time = 9.125;
        p.assistantProject()->structures[0]->cell.length_a.value = 7.25;
        f->running_ = true;
        f->submitted_single_joint_ = true;
        f->submitted_attempt_ = f->latest_attempt_ = 2;
        f->restoreAcceptedOnStop(41);
        edi::FitReport result;
        result.status = edi::FitStatus::DONE;
        result.result.emplace();
        f->ended(result);
        QVERIFY2(p.assistantProject()->fit_result.fitting_time == 1.375 &&
                 p.assistantProject()->structures[0]->cell.length_a.value.get() == acceptedCell,
                 "Transport interruption during fit B must restore fit A's model and record together");
    }
};
}
QTEST_MAIN(edi_app::TrialLockTests)
#include "independent_lock.moc"
