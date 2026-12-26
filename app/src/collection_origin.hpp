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
    Q_PROPERTY(QString folder MEMBER folder CONSTANT)
    Q_PROPERTY(int leftOut MEMBER left_out CONSTANT)

   public:
    QString id;
    QString digest;
    QString url;
    // The web address of the folder a file was listed in, when it came as one of a folder's row: linked, those files
    // are one scan of that folder (P4, P5).
    QString folder;
    // Files of its collection entry or web folder were left out that a link to the whole would list again.
    bool partial = false;
    // How many files of its entry or web folder were left out of the load, for whatever reason; Messages names them.
    int left_out = 0;
    bool operator==(const CollectionOrigin&) const = default;
};

}  // namespace edi_app
