// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QString>
#include <QStringList>

#include <string>

#include "edi/io.hpp"

namespace edi_app {

// The file types measured data is loaded from, with their dots: From file… and From web… both read these two lists.
// Patterns and, for .int and .hkl, reflections: text files, GSAS data files among them, and diffractometer data files.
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
    return {QStringLiteral(".nxs"), QStringLiteral(".nx5"), QStringLiteral(".h5"), QStringLiteral(".hdf5")};
}

}  // namespace edi_app
