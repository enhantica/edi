// SPDX-License-Identifier: BSD-3-Clause
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPluginLoader>
#include <QProcess>
#include <QQuickWindow>
#include <QSvgRenderer>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "assistant_providers.hpp"
#include "build_version.hpp"
#include "codex_agent.hpp"
#include "desktop_updates.hpp"
#include "edi/io.hpp"
#if EDI_APP_VOICE
#include "speech_recogniser.hpp"
#include "voice_input.hpp"
#endif

#if EDI_APP_VOICE
namespace {

// What the microphone needs, as the app's voice input uses it (ADR-0107): the installed detector loads and finds no
// speech in a second of silence, and the installed model loads and recognises that second; the text may be empty.
bool voice_recognises(const QString& model, const QString& detector) {
    if (model.isEmpty() || detector.isEmpty())
        return false;
    std::string error;
    auto speech = edi_app::SpeechDetector::load(QFileInfo(detector).filesystemAbsoluteFilePath(), error);
    if (!speech)
        return false;
    const std::vector<float> silence(edi_app::SpeechRecogniser::sample_rate, 0.0F);
    const auto probabilities = speech->probabilities(silence);
    if (probabilities.empty() || *std::max_element(probabilities.begin(), probabilities.end()) >= 0.5F)
        return false;
    auto recogniser = edi_app::SpeechRecogniser::load(QFileInfo(model).filesystemAbsoluteFilePath(), error);
    if (!recogniser)
        return false;
    return recogniser->recognise(silence, {}).error.empty();
}

// Qt links its macOS microphone permission plugin only when the bundle's Info.plist declares the microphone at build
// time; without it every request is refused.
bool microphone_permission_backend() {
#if defined(Q_OS_MACOS)
    for (const auto& plugin : QPluginLoader::staticPlugins()) {
        if (plugin.metaData().value(QStringLiteral("className")).toString().contains(QStringLiteral("Microphone"),
                                                                                       Qt::CaseInsensitive))
            return true;
    }
    return false;
#else
    return true;
#endif
}

}  // namespace
#endif

void start_installer_smoke(QQuickWindow& window, const QString& output) {
    QTimer::singleShot(1500, &window, [&window, output] {
        QJsonObject report{
            {"schema", "edi.installer-smoke/1"}, {"qt", qVersion()}, {"passed", false}};
        try {
            if (!QDir().mkpath(output))
                throw std::runtime_error("Cannot create smoke output directory");
            const auto version = QString::fromUtf8(edi_app::app_version());
            report.insert("app_version", version);
            if (edi_app::release_version_key(version)) {
                QFile history(QStringLiteral(":/edi/releases.json"));
                if (!history.open(QIODevice::ReadOnly))
                    throw std::runtime_error("Bundled release history is missing");
                const auto bytes = history.readAll();
                bool valid = false;
                const auto entries = edi_app::release_changes(bytes, version, &valid, EDI_INSTALLER_CALENDAR_PREVIEW);
                if (!valid || entries.isEmpty() ||
                    entries.first().toMap().value("version").toString() != version)
                    throw std::runtime_error(
                        "Bundled release history does not contain this application release");
                report.insert(
                    "release_history_sha256",
                    QString::fromLatin1(
                        QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()));
            }
            for (const auto& name :
                 {QStringLiteral("App.svg"), QStringLiteral("AssistantSpinner.svg")}) {
                const auto path = QStringLiteral(":/qt/qml/edi/app/resources/logo/") + name;
                QSvgRenderer vector(path);
                QImageReader reader(path);
                if (!vector.isValid() || reader.read().isNull())
                    throw std::runtime_error(
                        (QStringLiteral("Bundled SVG image cannot be decoded: ") + name +
                         QStringLiteral(": ") + reader.errorString())
                            .toStdString());
            }
            report.insert("svg_images", true);
            QTemporaryDir project_dir;
            if (!project_dir.isValid())
                throw std::runtime_error("Cannot create smoke project directory");
            const QString resource = QStringLiteral(":/edi/installer-smoke/");
            QDirIterator files(resource, QDir::Files, QDirIterator::Subdirectories);
            while (files.hasNext()) {
                const auto source = files.next();
                const auto target = project_dir.filePath(source.mid(resource.size()));
                if (!QDir().mkpath(QFileInfo(target).path()) || !QFile::copy(source, target))
                    throw std::runtime_error("Cannot unpack embedded smoke project");
            }
            auto project = edi::load_project(project_dir.path().toStdString());
            project.calculate();
            const auto& values = project.experiments[0]->data->intensity_calc;
            if (values.empty()) throw std::runtime_error("Engine returned an empty pattern");
            double sum = 0;
            const auto& status = project.experiments[0]->data->calc_status;
            if (status.size() != values.size())
                throw std::runtime_error("Engine returned incomplete status");
            for (std::size_t i = 0; i < values.size(); ++i) {
                if (status[i] == "excl") continue;
                const auto value = values[i];
                if (!std::isfinite(value))
                    throw std::runtime_error("Engine returned non-finite intensity");
                sum += std::abs(value);
            }
            if (!(sum > 0)) throw std::runtime_error("Engine returned a zero pattern");
            report.insert("calculated_points", static_cast<qint64>(values.size()));
            const auto helper = edi_app::CodexAgent::executable();
            const bool assistantAvailable = !helper.isEmpty();
            // The app offers the assistant when any provider's runtime is installed, as
            // ApplicationInfo decides (app_info.cpp).
            bool anyAvailable = false;
            for (const auto id : {edi_app::AssistantProviderId::ChatGpt,
                                  edi_app::AssistantProviderId::Claude,
                                  edi_app::AssistantProviderId::Copilot})
                anyAvailable = anyAvailable || edi_app::assistant_provider_available(id);
            const auto* aiTab = window.findChild<QObject*>("preferences.tab.aiAssistance");
            if (!aiTab || aiTab->property("enabled").toBool() != anyAvailable)
                throw std::runtime_error("AI preferences do not match the installed components");
            if (!anyAvailable) {
                auto* robot = window.findChild<QObject*>("assistant.toggle");
                auto* dialog = window.findChild<QObject*>("assistant.desktopOnly");
                if (!robot || !robot->property("enabled").toBool() || !dialog ||
                    !QMetaObject::invokeMethod(robot, "clicked") ||
                    !dialog->property("visible").toBool())
                    throw std::runtime_error("The assistant button did not explain the missing component");
                QMetaObject::invokeMethod(dialog, "close");
            }
            report.insert("assistant_available", assistantAvailable);
            // The voice component's model and detector, found and of their stated sizes on a processor that can run
            // them, whether they work as the microphone uses them, and whether macOS can be asked for the microphone
            // (ADR-0107).
#if EDI_APP_VOICE
            const auto voiceModel = edi_app::VoiceInput::installedModel();
            const auto voiceDetector = edi_app::VoiceInput::installedDetector();
            report.insert("voice_available", !voiceModel.isEmpty() && !voiceDetector.isEmpty() &&
                                                 edi_app::SpeechRecogniser::cpu_supported());
            report.insert("voice_recognition", voice_recognises(voiceModel, voiceDetector));
            report.insert("microphone_permission_backend", microphone_permission_backend());
#else
            report.insert("voice_available", false);
            report.insert("voice_recognition", false);
            report.insert("microphone_permission_backend", false);
#endif
            if (!helper.isEmpty()) {
                QProcess process;
                process.start(helper, {QStringLiteral("--version")});
                if (!process.waitForStarted(5000) || !process.waitForFinished(10000) ||
                    process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
                    throw std::runtime_error("Bundled assistant runtime did not start");
                report.insert("assistant",
                              QString::fromUtf8(process.readAllStandardOutput()).trimmed());
            }
            // Claude and GitHub Copilot are components of their own (ADR-0108): each installed
            // one must start.
            const std::array<std::pair<QString, edi_app::AssistantProviderId>, 2> providers{{
                {QStringLiteral("claude"), edi_app::AssistantProviderId::Claude},
                {QStringLiteral("copilot"), edi_app::AssistantProviderId::Copilot},
            }};
            for (const auto& [key, id] : providers) {
                const bool available = edi_app::assistant_provider_available(id);
                report.insert(key + QStringLiteral("_available"), available);
                if (!available) continue;
                QProcess process;
                process.start(edi_app::assistant_provider_executable(id),
                              {QStringLiteral("--version")});
                if (!process.waitForStarted(5000) || !process.waitForFinished(20000) ||
                    process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
                    throw std::runtime_error("Bundled " + key.toStdString() +
                                             " runtime did not start");
                report.insert(key, QString::fromUtf8(process.readAllStandardOutput()).trimmed());
            }
            const auto image = window.grabWindow();
            if (image.isNull() || !image.save(QDir(output).filePath("window.png")))
                throw std::runtime_error("Application did not render a window");
            report.insert("passed", true);
        } catch (const std::exception& error) {
            report.insert("error", QString::fromUtf8(error.what()));
        }
        QFile receipt(QDir(output).filePath("result.json"));
        const auto bytes = QJsonDocument(report).toJson();
        const bool written =
            receipt.open(QIODevice::WriteOnly) && receipt.write(bytes) == bytes.size();
        receipt.close();
        QCoreApplication::exit(written && report.value("passed").toBool() ? 0 : 1);
    });
}
