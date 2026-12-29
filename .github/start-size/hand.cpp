// SPDX-License-Identifier: BSD-3-Clause
// Does in a released app what a person does before closing it, by pressing its own buttons: EDI_HAND=draft types a text for
// the assistant and leaves it unsent, EDI_HAND=fit opens EDI_HAND_PROJECT and starts its fit. It says "ready" in
// EDI_HAND_OUT and does no more, but for "Don't save" when the app asks. Loaded by QT_QPA_GENERIC_PLUGINS=hand.
#include <QElapsedTimer>
#include <QFile>
#include <QGenericPlugin>
#include <QGuiApplication>
#include <QPointer>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>

namespace {

class Hand : public QObject {
    Q_OBJECT

   public:
    Hand() : out_(qEnvironmentVariable("EDI_HAND_OUT")), draft_(qEnvironmentVariable("EDI_HAND") == QLatin1String("draft")) {
        if (!out_.open(QIODevice::WriteOnly | QIODevice::Truncate)) return;
        connect(&tick_, &QTimer::timeout, this, &Hand::act);
        tick_.start(100);
        clock_.start();
    }

   private:
    void say(const QString& line) {
        out_.write(QByteArray::number(clock_.elapsed()) + " ms  " + line.toUtf8() + '\n');
        out_.flush();
    }
    void next(const QString& done) {
        say(done);
        ++stage_;
        since_.start();
    }
    [[nodiscard]] QQuickItem* shown(const QString& name) const {
        QList<QQuickItem*> all{window_->contentItem()};
        for (qsizetype at = 0; at < all.size(); ++at) {
            if (all[at]->objectName() == name && all[at]->isVisible()) return all[at];
            all.append(all[at]->childItems());
        }
        return nullptr;
    }
    bool press(const QString& name) {
        auto* item = shown(name);
        if (item == nullptr || !item->isEnabled()) return false;
        // The status bar's items are no Qt buttons: they have the signal alone.
        return QMetaObject::invokeMethod(item, item->metaObject()->indexOfMethod("click()") >= 0 ? "click" : "clicked");
    }
    static QObject* part(QObject* of, const char* name) { return of == nullptr ? nullptr : of->property(name).value<QObject*>(); }

    void act() {
        if (window_ == nullptr) {
            for (auto* window : QGuiApplication::topLevelWindows())
                if (auto* main = qobject_cast<QQuickWindow*>(window); main != nullptr && main->isVisible() && main->property("geometryRestored").toBool()) window_ = main;
            if (window_ == nullptr) return;
            since_.start();
        }
        if (press(QStringLiteral("crash.dismiss"))) say(QStringLiteral("the app said that its last session ended unexpectedly"));
        if (press(QStringLiteral("unsavedChanges.discard"))) say(QStringLiteral("the app asked about unsaved changes: not saved"));
        if (stage_ == 99) return;
        if (since_.elapsed() > 60000) {
            say(QStringLiteral("failed: step %1 did not end").arg(stage_));
            stage_ = 99;
            return;
        }
        auto* engine = qmlEngine(window_->contentItem());
        auto* session = engine == nullptr ? nullptr : engine->singletonInstance<QObject*>("edi.app", "Session");
        if (session == nullptr || since_.elapsed() < 1500) return;
        draft_ ? write(session) : fit(session);
    }

    void write(QObject* session) {
        auto* assistant = part(session, "assistant");
        const auto text = qEnvironmentVariable("EDI_HAND_TEXT");
        switch (stage_) {
            case 0:
                if (press(QStringLiteral("home.start"))) next(QStringLiteral("a new project"));
                break;
            case 1:
                if (press(QStringLiteral("assistant.toggle"))) next(QStringLiteral("the assistant is open"));
                break;
            case 2:
                if (QMetaObject::invokeMethod(assistant, "signIn")) next(QStringLiteral("connecting"));
                break;
            case 3:
                if (assistant->property("connected").toBool() && assistant->property("draftAdmissionReady").toBool()) next(QStringLiteral("connected"));
                break;
            case 4:
                if (auto* field = shown(QStringLiteral("assistant.composer")); field != nullptr && field->setProperty("text", text)) next(QStringLiteral("the text is in the box"));
                break;
            default:
                if (assistant->property("sessionDraft").toString() == text) next(QStringLiteral("ready"));
                if (stage_ == 6) finish();
        }
    }

    void fit(QObject* session) {
        auto* project = part(session, "project");
        switch (stage_) {
            case 0: {
                bool opened = false;
                QMetaObject::invokeMethod(session, "openProject", Q_RETURN_ARG(bool, opened), Q_ARG(QUrl, QUrl::fromLocalFile(qEnvironmentVariable("EDI_HAND_PROJECT"))));
                if (opened) next(QStringLiteral("opened"));
                break;
            }
            case 1:
                if (project != nullptr && !project->property("calculating").toBool() && press(QStringLiteral("appBar.tab.analysis"))) next(QStringLiteral("on Analysis"));
                break;
            case 2:
                if (press(QStringLiteral("statusBar.fit.button"))) next(QStringLiteral("Fit pressed"));
                break;
            default:
                if (auto* running = part(project, "fit"); running != nullptr && running->property("running").toBool()) {
                    next(QStringLiteral("ready, the fit runs"));
                    finish();
                }
        }
    }

    void finish() {
        stage_ = 99;
        // Where the system's own close message cannot be sent from outside.
        if (qEnvironmentVariableIsSet("EDI_HAND_CLOSE")) QTimer::singleShot(500, window_, [this] { window_->close(); });
    }

    QFile out_;
    bool draft_;
    QTimer tick_;
    QElapsedTimer clock_, since_;
    QPointer<QQuickWindow> window_;
    int stage_ = 0;
};

}  // namespace

class HandPlugin : public QGenericPlugin {
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QGenericPluginFactoryInterface_iid FILE "hand.json")

   public:
    QObject* create(const QString& key, const QString&) override {
        return key.compare(QLatin1String("hand"), Qt::CaseInsensitive) == 0 ? new Hand : nullptr;
    }
};

#include "hand.moc"
