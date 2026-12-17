// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

namespace edi_app {

// One of the core's file families (edi/file_families.hpp), with the filter a file chooser shows for it.
struct FileFamilyLine {
    Q_GADGET
    QML_VALUE_TYPE(fileFamilyLine)
    Q_PROPERTY(QString key MEMBER key CONSTANT)
    Q_PROPERTY(QString name MEMBER name CONSTANT)
    Q_PROPERTY(QStringList extensions MEMBER extensions CONSTANT)
    Q_PROPERTY(QString nameFilter MEMBER name_filter CONSTANT)
    Q_PROPERTY(bool available MEMBER available CONSTANT)

   public:
    QString key;
    QString name;
    QStringList extensions;
    QString name_filter;
    bool available = true;
};

// The core's file families for LoadFileMenu, the one QML file that asks for them.
class FileFamilies : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

   public:
    using QObject::QObject;
    // `sampleForm`: "powder" or "single crystal", as an experiment's sampleFormToken.
    Q_INVOKABLE QList<edi_app::FileFamilyLine> measured(const QString& sampleForm) const;
    Q_INVOKABLE QList<edi_app::FileFamilyLine> instrument() const;
};

}  // namespace edi_app
