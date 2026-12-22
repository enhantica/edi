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
    // The value asked for, and the detector bank it is for when every bank has its own, with the bank's file when the load
    // has several. `item` is the key of the answer, one for each field.
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString bank MEMBER bank CONSTANT)
    Q_PROPERTY(QString file MEMBER file CONSTANT)

   public:
    QString item;
    double value = 0;
    bool present = false;
    bool optional = false;
    QString name;
    QString bank;
    QString file;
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
    Q_PROPERTY(bool hasUnmeasured MEMBER hasUnmeasured CONSTANT)
    Q_PROPERTY(bool onlyUnmeasured MEMBER onlyUnmeasured CONSTANT)
    Q_PROPERTY(bool linkable MEMBER linkable CONSTANT)
    Q_PROPERTY(bool copy MEMBER copy CONSTANT)
    Q_PROPERTY(bool online MEMBER online CONSTANT)

   public:
    bool active = false;
    QList<DataLoadEssential> essentials;
    bool detector = false;
    bool powder = false;
    bool timeOfFlight = false;
    bool hasRegions = false;
    bool hasUnmeasured = false;   // some regions hold points that were not measured
    bool onlyUnmeasured = false;  // and no other region was found
    // ADR-0130: one measured-data file from a data collection or a web address may be linked instead of copied; the
    // storage choice's preset, ADR-0069's rule (copied up to 50 MiB).
    bool linkable = false;
    bool copy = true;
    bool online = false;  // the file came from a collection or a web address, not from a local file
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
