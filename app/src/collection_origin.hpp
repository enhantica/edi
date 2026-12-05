// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace edi_app {

// Where a downloaded data file came from: its collection entry and the file's digest (edi ADR-0075), or its web
// address (ADR-0130), so a linked dataset is downloaded again when a fit needs it.
struct CollectionOrigin {
    Q_GADGET
    QML_VALUE_TYPE(collectionOrigin)
    Q_PROPERTY(QString id MEMBER id CONSTANT)
    Q_PROPERTY(QString digest MEMBER digest CONSTANT)
    Q_PROPERTY(QString url MEMBER url CONSTANT)

   public:
    QString id;
    QString digest;
    QString url;
    bool operator==(const CollectionOrigin&) const = default;
};

}  // namespace edi_app
