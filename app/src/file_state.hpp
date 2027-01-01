// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QFileInfo>
#include <QJsonObject>
#include <QString>

namespace edi_app {

// A file as a save identifies it without reading it (ADR-0069): where it is, its size, when its bytes last changed and,
// where the file system keeps one, when the file itself last changed. A file put in its place with the same size and
// write time still gets a new change time.
QJsonObject file_state(const QString& path);

// A scan's frame as the last look of a save knows it again (ADR-0069), from one look-up: its size, write time, change
// time where the file system keeps one, and which file it is.
QJsonObject frame_state(const QFileInfo& frame);

// Whether the file now at a frame's name is not the one noted. The save's own links move a frame's change time, so it
// counts alone only when noted after them (`settled`); before, only with another file. Another file alone does not
// count: some network folders number their files anew.
bool frame_replaced(const QJsonObject& noted, const QJsonObject& now);

}  // namespace edi_app
