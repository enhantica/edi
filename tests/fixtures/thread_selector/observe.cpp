#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJSValue>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <bit>
#include <cstdint>
#include <thread>

#include "edi/io.hpp"
#include "edi/threading.hpp"
#include "engine_observer.hpp"
#include "session.hpp"
#include "example_list_model.hpp"
#if defined(Q_OS_WASM)
#include <emscripten.h>
EM_JS_DEPS(thread_selector, "$stringToNewUTF8,$UTF8ToString");
#endif
namespace {
QString wanted(const char* name, const char* fallback) {
#if defined(Q_OS_WASM)
    char* p = reinterpret_cast<char*>(EM_ASM_PTR(
        {
            return stringToNewUTF8(new URL(location.href).searchParams.get(UTF8ToString($0)) ||
                                   UTF8ToString($1));
        },
        name, fallback));
    QString result = QString::fromUtf8(p);
    free(p);
    return result;
#else
    return QString::fromUtf8(qgetenv(name).isEmpty() ? QByteArray(fallback) : qgetenv(name));
#endif
}
void publish(const QJsonObject& result) {
    const auto bytes = QJsonDocument(result).toJson(QJsonDocument::Compact);
#if defined(Q_OS_WASM)
    EM_ASM(
        { globalThis.__threadSelectorObservation = JSON.parse(UTF8ToString($0)); },
        bytes.constData());
#else
    QFile out(wanted("THREAD_SELECTOR_OUTPUT", "thread-selector.json"));
    if (out.open(QIODevice::WriteOnly)) out.write(bytes);
    QCoreApplication::quit();
#endif
}
// The counts the list offers, in its order; 0 is Auto.
QList<int> offered(const QObject* selector) {
    QList<int> counts;
    if (!selector) return counts;
    const auto values = selector->property("values");
    const auto list = values.canConvert<QJSValue>() ? values.value<QJSValue>().toVariant().toList()
                                                    : values.toList();
    for (const auto& value : list) counts.append(value.toInt());
    return counts.isEmpty() ? values.value<QList<int>>() : counts;
}
bool choose(QObject* selector, int count) {
    const auto index = offered(selector).indexOf(count);
    if (index < 0) return false;
    selector->setProperty("currentIndex", static_cast<int>(index));
    return QMetaObject::invokeMethod(selector, "activated", Q_ARG(int, static_cast<int>(index)));
}
QString bits(double value) { return QString::number(std::bit_cast<std::uint64_t>(value), 16); }
QJsonArray pattern(const edi::Project& p) {
    QJsonArray result;
    for (const auto& experiment : p.experiments) {
        const auto values = experiment->data->intensity_calc.values();
        const QByteArray bytes(reinterpret_cast<const char*>(values.data()),
                               static_cast<qsizetype>(values.size() * sizeof(double)));
        result.append(QString::fromLatin1(
            QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex()));
    }
    return result;
}
QJsonObject scientific(const edi::FitResultBase& fit, const edi::Project& p) {
    QJsonObject values, uncertainty;
    for (const auto& [name, value] : fit.values)
        values[QString::fromStdString(name)] = bits(value);
    for (const auto& [name, value] : fit.uncertainty)
        uncertainty[QString::fromStdString(name)] = bits(value);
    return {{"values", values},
            {"uncertainty", uncertainty},
            {"rwp", bits(fit.rwp)},
            {"chi2", bits(fit.reduced_chi_square)},
            {"iterations", fit.iterations},
            {"converged", fit.converged},
            {"status", static_cast<int>(fit.status)},
            {"pattern", pattern(p)}};
}
}  // namespace
void thread_selector_environment() {
#if defined(Q_OS_WASM)
    // Explicit caller environment, planted before the browser's first actual engine fill.
    setenv("OMP_NUM_THREADS", "3", 1);
    const auto escape = wanted("THREAD_SELECTOR_ESCAPE", "").toUtf8();
    setenv("THREAD_SELECTOR_ESCAPE", escape.constData(), 1);
    const auto collection = wanted("THREAD_SELECTOR_COLLECTION", "").toUtf8();
    if (collection.isEmpty()) qFatal("Thread selector observations require the fixed collection");
    qputenv("EDI_ONLINE_SOURCES", "cod=" + collection + ";easydiffraction=" + collection);
#endif
}
void thread_selector_settings(QQmlApplicationEngine& engine) {
    engine.rootContext()->setContextProperty("threadSelectorEscape",
                                             wanted("THREAD_SELECTOR_ESCAPE", ""));
#if !defined(Q_OS_WASM)
    const auto file = QString::fromUtf8(qgetenv("THREAD_SELECTOR_SETTINGS_FILE"));
    if (file.isEmpty()) qFatal("Thread selector observations require private machine settings");
    engine.rootContext()->setContextProperty("pySettingsPath",
                                             QUrl::fromLocalFile(file).toString());
#else
    static_cast<void>(engine);
#endif
}
void thread_selector_install(QQmlApplicationEngine& engine) {
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().constFirst());
    auto* session = engine.singletonInstance<edi_app::Session*>("edi.app", "Session");
    auto* deadline = new QTimer(window);
    deadline->setSingleShot(true);
    QObject::connect(deadline, &QTimer::timeout, window, [] {
        publish({{"error", "Actual selector work exceeded its bounded observation deadline"}});
    });
    deadline->start(120000);
    // A slow start applies the saved preferences late, and until then no count is set. An app that
    // never sets one is read after 5 s as it is.
    auto* ready = new QTimer(window);
    QObject::connect(ready, &QTimer::timeout, window, [=, looks = 0]() mutable {
        if (edi::engine_threads_setting() == 0 && ++looks < 10) return;
        ready->stop();
        QJsonObject result{{"initialSetting", edi::engine_threads_setting()}};
        auto* dialog = window->findChild<QObject*>("preferences");
        if (dialog) QMetaObject::invokeMethod(dialog, "open");
        auto* performance = window->findChild<QObject*>("preferences.tab.performance");
        if (performance && !QMetaObject::invokeMethod(performance, "click"))
            QMetaObject::invokeMethod(performance, "clicked");
        auto* selector = window->findChild<QQuickItem*>("preferences.engineThreads");
        result["selectorUsable"] = selector && selector->isVisible() && selector->isEnabled();
        const auto choice = wanted("THREAD_SELECTOR_COUNT", "read");
        const auto counts = offered(selector);
        // "restore" takes 4 cores first and Auto after it; "all" is the last entry.
        const int first = choice == "restore" ? 4 : choice == "all" && !counts.isEmpty() ? counts.last() : choice.toInt();
        if (choice != "read" && !choose(selector, first))
            result["error"] = "The list of core counts does not offer " + choice;
        if (choice == "restore") {
            result["beforeAuto"] = edi::engine_threads_setting();
            choose(selector, 0);
        }
        QJsonArray listed;
        for (const int count : counts) listed.append(count);
        result["offered"] = listed;
        const int index = selector ? selector->property("currentIndex").toInt() : -1;
        result["selectedCount"] = index >= 0 && index < counts.size() ? counts[index] : -1;
        result["setting"] = edi::engine_threads_setting();
        result["reportedWorkers"] = edi::engine_threading().workers;
        result["environment"] = QString::fromUtf8(qgetenv("OMP_NUM_THREADS"));
        if (dialog) QMetaObject::invokeMethod(dialog, "close");
        if (!edi_app::ExampleListModel::bundledIds().contains("pd-neut-cwl_cosio-d20")) {
            result["error"] = "Example precondition: the selector's measured CW vehicle must be bundled";
            publish(result);
            return;
        }
        const auto measure = [=]() mutable {
            // In the browser an example opens as an unsaved project: it has no location yet, and its files are in the
            // folder its archive was unpacked to.
            const auto location = session->projectLocation().toStdString();
            const auto directory = location.empty() ? session->project()->project().scan_data_root : location;
            std::thread([=]() mutable {
                try {
                    auto project = edi::load_project(directory);
                    thread_selector_reset();
                    project.calculate();
                    result["calculationFills"] =
                        QJsonDocument::fromJson(thread_selector_report()).array();
                    result["calculated"] = pattern(project);
                    thread_selector_reset();
                    const auto fit = project.fit();
                    result["fitFills"] = QJsonDocument::fromJson(thread_selector_report()).array();
                    result["scientific"] = scientific(fit, project);
                } catch (const std::exception& error) {
                    result["error"] = error.what();
                }
                QMetaObject::invokeMethod(
                    window,
                    [=] {
                        deadline->stop();
                        publish(result);
                    },
                    Qt::QueuedConnection);
            }).detach();
        };
        // The example is fetched from a collection and opens after the call returns.
        QObject::connect(session, &edi_app::Session::exampleOpenFinished, window,
                         [=](const QString&, bool opened) mutable {
                             if (!opened) {
                                 result["error"] = session->lastError();
                                 publish(result);
                                 return;
                             }
                             // Let the first calculation of the view finish before observing ours.
                             QTimer::singleShot(1200, window, measure);
                         });
        if (!session->openExample("pd-neut-cwl_cosio-d20")) {
            result["error"] = session->lastError();
            publish(result);
        }
    });
    ready->start(500);
}
