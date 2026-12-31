// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QCoreApplication>
#include <QString>
#include <QStringList>

#include <string>
#include <vector>

#include "edi/file_families.hpp"
#include "edi/io.hpp"

namespace edi_app {

// The file types From online database… and From web address… take, with their dots: the same families the load menus list
// (edi/file_families.hpp). Patterns and, for .int and .hkl, reflections: text files, GSAS data files among them, and
// diffractometer data files.
inline QStringList text_data_types() {
    QStringList types;
    for (const std::string& extension : edi::text_data_extensions()) types.append(QString::fromStdString(extension));
    for (const std::string& extension : edi::gsas_data_extensions()) types.append(QString::fromStdString(extension));
    // .raw is GSAS's, Bruker's and STOE's.
    for (const std::string& extension : edi::instrument_data_extensions())
        if (!types.contains(QString::fromStdString(extension))) types.append(QString::fromStdString(extension));
    return types;
}
// NeXus and HDF5 files: powder patterns, one or a series.
inline QStringList hdf5_data_types() {
    QStringList types;
    for (const edi::FileFamily& family : edi::measured_file_families(edi::SampleFormEnum::POWDER))
        if (family.key == "nexus")
            for (const std::string& extension : family.extensions) types.append(QString::fromStdString(extension));
    return types;
}
// What a folder's files are read as: the experiment's own kind of data, or any kind for an experiment still to be made.
inline std::vector<edi::DataKind> folder_data_kinds(const edi::ExperimentBase* experiment) {
    std::vector<edi::DataKind> kinds;
    if (experiment != nullptr) {
        kinds.push_back(edi::data_kind(static_cast<const edi::BraggPdExperiment&>(*experiment)));  // the only kind a project holds
    } else {
        kinds.resize(3);
        kinds[1].beam_mode = edi::BeamModeEnum::TIME_OF_FLIGHT;
        kinds[2].reflections = true;
    }
    for (edi::DataKind& kind : kinds) kind.defer_axis = true;  // the load asks for what a conversion lacks
    return kinds;
}
// The files of a folder that do not load, by name, with the reader's refusal of the first.
struct FolderLeftOut {
    QStringList names;
    QString why;
};
// The files a folder's load left out, named: the details of its message or of its refusal.
inline QString unread_folder_files(const QStringList& names) {
    return QCoreApplication::translate("DataFiles", "Files edi cannot read: %1").arg(names.join(QStringLiteral(", ")));
}
// The same for a folder of which nothing loads: the first file's refusal says why.
inline QString unread_folder(const FolderLeftOut& left) {
    return left.names.isEmpty() ? QString() : unread_folder_files(left.names) + QLatin1Char('\n') + left.why;
}
// The files of a web folder that edi does not save under their names, named.
inline QString unsaved_folder_files(const QStringList& names) {
    return QCoreApplication::translate("DataFiles", "Files whose names are not only letters without accents, digits, '.', '_' and '-': %1")
        .arg(names.join(QStringLiteral(", ")));
}
// The message of a folder loaded without some files: one sentence, then `details`, which names them.
inline QString left_out_of_folder(const QString& details) {
    return QCoreApplication::translate("DataFiles", "Some files of the folder were left out") + QLatin1Char('\n') + details;
}
inline QString left_out_of_folder(const QStringList& names) { return left_out_of_folder(unread_folder_files(names)); }

}  // namespace edi_app
