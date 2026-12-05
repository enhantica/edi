// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace edi_app {

struct DataLoadEssential {
    Q_GADGET
    QML_VALUE_TYPE(dataLoadEssential)
    Q_PROPERTY(QString item MEMBER item CONSTANT)
    Q_PROPERTY(double value MEMBER value CONSTANT)
    Q_PROPERTY(bool present MEMBER present CONSTANT)
    Q_PROPERTY(bool optional MEMBER optional CONSTANT)
    // The instrument file that supplied it (edi ADR-0129): shown filled and read-only, for an OK, never answered.
    Q_PROPERTY(QString source MEMBER source CONSTANT)

   public:
    QString item;
    double value = 0;
    bool present = false;
    bool optional = false;
    QString source;
    bool operator==(const DataLoadEssential&) const = default;
};

struct DataLoadQuestion {
    Q_GADGET
    QML_VALUE_TYPE(dataLoadQuestion)
    Q_PROPERTY(bool active MEMBER active CONSTANT)
    Q_PROPERTY(QList<edi_app::DataLoadEssential> essentials MEMBER essentials CONSTANT)
    Q_PROPERTY(bool detector MEMBER detector CONSTANT)
    Q_PROPERTY(bool powder MEMBER powder CONSTANT)
    Q_PROPERTY(bool timeOfFlight MEMBER timeOfFlight CONSTANT)
    Q_PROPERTY(bool hasRegions MEMBER hasRegions CONSTANT)

   public:
    bool active = false;
    QList<DataLoadEssential> essentials;
    bool detector = false;
    bool powder = false;
    bool timeOfFlight = false;
    bool hasRegions = false;
    bool operator==(const DataLoadQuestion&) const = default;
};

struct DataLoadAnswer {
    Q_GADGET
    QML_VALUE_TYPE(dataLoadAnswer)
    Q_PROPERTY(QString item MEMBER item CONSTANT)
    Q_PROPERTY(double value MEMBER value CONSTANT)

   public:
    QString item;
    double value = 0;
    bool operator==(const DataLoadAnswer&) const = default;
};

struct DataLoadRefusal {
    Q_GADGET
    QML_VALUE_TYPE(dataLoadRefusal)
    Q_PROPERTY(QString item MEMBER item CONSTANT)
    Q_PROPERTY(QString message MEMBER message CONSTANT)

   public:
    QString item;
    QString message;
    bool operator==(const DataLoadRefusal&) const = default;
};

}  // namespace edi_app
