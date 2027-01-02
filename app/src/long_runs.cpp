// SPDX-License-Identifier: BSD-3-Clause
#include "long_runs.hpp"

#include <QQuickTextDocument>
#include <QTextBoundaryFinder>
#include <QTextDocument>
#include <utility>

namespace edi_app {
namespace {
// Qt reads a run without a possible line break to its end for each of its lines: 256 KB kept the app busy for seconds.
// Broken anywhere it reads each line once, and such a run has the same lines either way.
bool holds_long_run(const QString& text) {
    constexpr qsizetype longest = 8192;
    qsizetype start = 0;
    for (qsizetype end = 0; end <= text.size(); ++end) {
        if (end < text.size() && !text[end].isSpace()) continue;
        if (end - start > longest) {
            // Chinese and the like break without a space.
            QTextBoundaryFinder breaks(QTextBoundaryFinder::Line, QStringView(text).sliced(start, end - start));
            for (qsizetype last = 0, next = breaks.toNextBoundary(); next >= 0; last = std::exchange(next, breaks.toNextBoundary()))
                if (next - last > longest) return true;
        }
        start = end + 1;
    }
    return false;
}
}  // namespace

QTextOption::WrapMode wrap_mode_for(const QString& text) {
    return holds_long_run(text) ? QTextOption::WrapAnywhere : QTextOption::WrapAtWordBoundaryOrAnywhere;
}

void wrap_long_runs(QQuickItem* field) {
    auto* shown = field ? field->property("textDocument").value<QQuickTextDocument*>() : nullptr;
    auto* document = shown ? shown->textDocument() : nullptr;
    if (!document) return;
    const auto fit = [field, document] {
        const auto wrap = static_cast<int>(wrap_mode_for(document->toPlainText()));
        if (field->property("wrapMode").toInt() != wrap) field->setProperty("wrapMode", wrap);
    };
    fit();
    // Told after the text has changed and before it is laid out.
    QObject::connect(document, &QTextDocument::contentsChange, field, fit);
}
}  // namespace edi_app
