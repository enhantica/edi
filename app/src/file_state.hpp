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

// A scan's frame as the last look of a save knows it again (ADR-0069): its size, write time, change time where the file
// system keeps one, and which file it is. Where the system gives no such look, only QFileInfo's size and write time.
QJsonObject frame_state(const QFileInfo& frame);

// A native absolute Windows path in the form that may be longer than 260 characters.
QString long_path(const QString& native);

// What tells the file now at a frame's name from the one noted: nothing, its change time alone (Touched: also a virus
// scanner or a cloud client moves it, so the bytes decide), or its size or write time. What could not be asked is no
// difference. The save's own links move a frame's change time, so it counts only when noted after them (`settled`);
// before, only with another file. Another file alone does not count: some network folders number their files anew.
enum class FrameChange { None, Touched, Replaced };
FrameChange frame_change(const QJsonObject& noted, const QJsonObject& now);

}  // namespace edi_app
