// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QObject>
#include <QString>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace edi_app {

// The core's file families (edi/file_families.hpp) for LoadFileMenu, the one QML file that asks for them: each a map of
// key, name, extensions, nameFilter and available.
class FileFamilies : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

   public:
    using QObject::QObject;
    // `sampleForm`: "powder" or "single crystal", as an experiment's sampleFormToken.
    Q_INVOKABLE QVariantList measured(const QString& sampleForm) const;
    Q_INVOKABLE QVariantList instrument() const;
};

}  // namespace edi_app
