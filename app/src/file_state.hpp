// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QJsonObject>
#include <QString>

namespace edi_app {

// A file as a save identifies it without reading it (ADR-0069): where it is, its size, when its bytes last changed and,
// where the file system keeps one, when the file itself last changed. A file put in its place with the same size and
// write time still gets a new change time.
QJsonObject file_state(const QString& path);

}  // namespace edi_app
