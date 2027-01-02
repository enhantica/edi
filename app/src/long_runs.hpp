// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <QQuickItem>
#include <QString>
#include <QTextOption>

namespace edi_app {
/// Anywhere for a text with a very long run without spaces, else between words where there is room.
QTextOption::WrapMode wrap_mode_for(const QString& text);
/// Keeps a text field's wrapping right for the text it holds.
void wrap_long_runs(QQuickItem* field);
}  // namespace edi_app
