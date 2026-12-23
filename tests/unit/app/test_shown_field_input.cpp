// SPDX-License-Identifier: BSD-3-Clause
// One shown press or typing into a control of a Qt Quick case, from its start to its completion.
#include <QtQml/qqml.h>
#include <QtTest/qtestcase.h>
#include <QtTest/qtestkeyboard.h>

#include <QCoreApplication>
#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QQuickWindow>
#include <QStringList>
#include <QVariantMap>
#include <exception>
#include <utility>

#include "assistant_widget_input.hpp"

class ShownFieldInput final : public QObject {
    Q_OBJECT
    using Input = edi_app::AssistantWidgetInput;

   public:
    using QObject::QObject;

    // Whether a press could be shown on the item now.
    Q_INVOKABLE bool usable(QQuickItem* item) const {
        if (item == nullptr || item->window() == nullptr) return false;
        const Input input(*item->window());
        return input.usableTarget(*item);
    }

    // `steps` is the order in which the request's own functions were called, the pointer was hidden
    // and the input became idle.
    Q_INVOKABLE QVariantMap run(QQuickItem* target, const QString& kind,
                                const QString& value) const {
        if (target == nullptr || target->window() == nullptr) return {};
        const QPointer<QQuickItem> original(target);
        const QPointer<QQuickWindow> window(target->window());
        Input input(*window);
        QStringList steps;
        bool done = false;
        bool delivered = false;
        Input::Request request;
        request.target = target;
        request.value = value;
        if (kind == QStringLiteral("form"))
            request.kind = Input::Kind::FormText;
        else if (kind == QStringLiteral("filter"))
            request.kind = Input::Kind::ParameterFilter;
        else
            request.kind = Input::Kind::Navigate;
        request.current = [original, window] { return original && original->window() == window; };
        request.restoreCurrent = request.current;
        request.prepareCommit = [&steps, kind] {
            steps.append(QStringLiteral("prepare"));
            return kind != QStringLiteral("refused");
        };
        request.finishCommit = [&steps] { steps.append(QStringLiteral("finish")); };
        request.completed = [&](bool ok, const QString&, edi_app::ControlCause) {
            steps.append(QStringLiteral("completed"));
            delivered = ok;
            done = true;
        };
        QObject::connect(&input, &Input::pointerHidden, &input,
                         [&steps] { steps.append(QStringLiteral("hidden")); });
        QObject::connect(&input, &Input::activeChanged, &input, [&steps](bool active) {
            if (!active) steps.append(QStringLiteral("idle"));
        });
        try {
            input.start(std::move(request));
        } catch (const std::exception& error) {
            return {{"delivered", false}, {"steps", QString::fromUtf8(error.what())}};
        }
        if (!QTest::qWaitFor([&done] { return done; }, 6000)) input.cancel();
        return {{"delivered", delivered}, {"steps", steps.join('|')}};
    }
};

static void registerShownFieldInput() {
    qmlRegisterType<ShownFieldInput>("ShownFieldInputs", 1, 0, "ShownFieldInput");
}
Q_COREAPP_STARTUP_FUNCTION(registerShownFieldInput)
#include "test_shown_field_input.moc"
