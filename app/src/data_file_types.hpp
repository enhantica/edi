// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QString>
#include <QStringList>

namespace edi_app {

// The file types measured data is loaded from, with their dots: From file… and From web… both read these two lists.
// Text files: patterns and, for .int and .hkl, reflections.
inline QStringList text_data_types() {
    return {QStringLiteral(".xye"), QStringLiteral(".xy"),  QStringLiteral(".dat"), QStringLiteral(".txt"),
            QStringLiteral(".csv"), QStringLiteral(".int"), QStringLiteral(".hkl")};
}
// NeXus and HDF5 files: powder patterns, one or a series.
inline QStringList hdf5_data_types() {
    return {QStringLiteral(".nxs"), QStringLiteral(".nx5"), QStringLiteral(".h5"), QStringLiteral(".hdf5")};
}

}  // namespace edi_app
