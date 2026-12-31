// SPDX-License-Identifier: BSD-3-Clause
// Hands a result written in tst_outgoing_data.qml to the code that decides what the assistant is sent.
#include "assistant_outgoing.hpp"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QtQml/qqml.h>
#include <exception>

class OutgoingDataProbe final : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    // What is sent of a result, its announced size and the length of its compact JSON, or that it is refused.
    Q_INVOKABLE QJsonObject sent(const QJsonObject& source) const {
        namespace outgoing = edi_app::outgoing;
        try {
            const auto size = outgoing::size(source, outgoing::Role::Result);
            const auto data = outgoing::project(source, outgoing::Role::Result, size);
            const auto wire = QJsonDocument(data).toJson(QJsonDocument::Compact);
            return QJsonObject{{"refused", false},
                               {"size", static_cast<double>(size)},
                               {"wire", static_cast<double>(wire.size())},
                               {"data", data}};
        } catch (const std::exception&) {
            return QJsonObject{{"refused", true}};
        }
    }
    // The app's own help text on a mapped structure.
    Q_INVOKABLE QString guidance() const {
        const auto text = edi_app::mapped_structure_guidance;
        return QString::fromLatin1(text.data(), static_cast<qsizetype>(text.size()));
    }
};
static void registerOutgoingDataProbe() {
    qmlRegisterSingletonType<OutgoingDataProbe>(
        "OutgoingDataReference", 1, 0, "OutgoingData",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new OutgoingDataProbe; });
}
Q_COREAPP_STARTUP_FUNCTION(registerOutgoingDataProbe)
#include "test_outgoing_data.moc"
