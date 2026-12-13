// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace edi_app {

// One bank of an instrument file.
struct InstrumentLoadSource {
    Q_GADGET
    QML_VALUE_TYPE(instrumentLoadSource)
    Q_PROPERTY(QString bank MEMBER bank CONSTANT)
    Q_PROPERTY(QString label MEMBER label CONSTANT)

   public:
    QString bank;
    QString label;
    bool operator==(const InstrumentLoadSource&) const = default;
};

// One block the file is loaded into: `source` is the proposed bank's index in the plan's sources, or -1.
struct InstrumentLoadBank {
    Q_GADGET
    QML_VALUE_TYPE(instrumentLoadBank)
    Q_PROPERTY(int block MEMBER block CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QString angle MEMBER angle CONSTANT)
    Q_PROPERTY(int source MEMBER source CONSTANT)
    Q_PROPERTY(bool unclear MEMBER unclear CONSTANT)

   public:
    int block = -1;
    QString name;
    QString angle;
    int source = -1;
    bool unclear = false;
    bool operator==(const InstrumentLoadBank&) const = default;
};

// What ProjectViewModel::planInstrumentLoad proposes; only `error` is set when the file cannot be read.
struct InstrumentLoadPlan {
    Q_GADGET
    QML_VALUE_TYPE(instrumentLoadPlan)
    Q_PROPERTY(QString error MEMBER error CONSTANT)
    Q_PROPERTY(bool direct MEMBER direct CONSTANT)
    Q_PROPERTY(QString file MEMBER file CONSTANT)
    Q_PROPERTY(QList<edi_app::InstrumentLoadSource> sources MEMBER sources CONSTANT)
    Q_PROPERTY(QList<edi_app::InstrumentLoadBank> banks MEMBER banks CONSTANT)
    Q_PROPERTY(QStringList notes MEMBER notes CONSTANT)

   public:
    QString error;
    bool direct = false;
    QString file;
    QList<InstrumentLoadSource> sources;
    QList<InstrumentLoadBank> banks;
    QStringList notes;
    bool operator==(const InstrumentLoadPlan&) const = default;
};

}  // namespace edi_app
