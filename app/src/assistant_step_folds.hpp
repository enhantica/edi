// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include "assistant_message_presentation.hpp"
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QString>

namespace edi_app::assistant_presentation {
// A step of the assistant that is done: a tool call that answered. A pending, refused or unconfirmed one, a question, a
// plan and an answered request stay rows of their own. `failedStep` says whether a done step's answer was a failure
// (the tool said so with `success` false): it folds like the others, under the failure's icon, never a tick (the
// owner, 2026-12-20).
inline bool doneStep(const QJsonObject& row) {
    if (row.value("kind") != "activity" || row.value("status") != "completed") return false;
    const auto payload = row.value("payload").toObject();
    const auto type = payload.value("type").toString();
    if (payload.value("decision").isString() || (type != "commandExecution" && type != "fileChange" && type != "webSearch" &&
        type != "mcpToolCall" && type != "dynamicToolCall" && type != "collabAgentToolCall")) return false;
    if (type == "commandExecution" && payload.value("status") != "completed") return false;
    const auto outcome = payload.value("nativeOutcome").toObject().value("status").toString();
    return outcome != "refused" && outcome != "failed" && outcome != "unconfirmed" && outcome != "applied_unconfirmed" && outcome != "partial";
}
inline bool failedStep(const QJsonObject& row) {
    const auto success = row.value("payload").toObject().value("success");
    return doneStep(row) && success.isBool() && !success.toBool();
}
inline bool finishedStep(const QJsonObject& row) { return doneStep(row); }
// Each step's number within its own group, as the group counts them: the steps of one "steps" row from 1, and likewise
// the steps between two such rows or two messages. A message has no number.
inline void numberSteps(QJsonArray& rows, const QList<bool>& finished) {
    int number = 0;
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const bool step = rows.at(i).toObject().value("kind") == "activity";
        const bool grouped = finished.value(i) && ((i > 0 && finished.value(i - 1)) || finished.value(i + 1));
        const bool before = i > 0 && finished.value(i - 1) && (finished.value(i) || (i > 1 && finished.value(i - 2)));
        if (grouped != before) number = 0;
        number = step ? number + 1 : 0;
        auto row = rows.at(i).toObject();
        row["number"] = number;
        rows[i] = row;
    }
}
// The rows the conversation shows: every run of two or more finished steps is one "steps" row, followed by its steps
// while its group (the run's first step) is in `open`. `finished` says which rows are finished steps. A closed row
// takes the id of its last step, so a notice shown after that step stays there.
inline QJsonArray foldSteps(const QJsonArray& rows, const QList<bool>& finished, const QSet<QString>& open) {
    QJsonArray shown;
    for (qsizetype i = 0; i < rows.size();) {
        auto end = i;
        while (end < rows.size() && finished.value(end)) ++end;
        if (end - i < 2) {
            shown.append(rows.at(i++));
            continue;
        }
        const auto first = rows.at(i).toObject();
        const auto group = first.value("id").toString();
        const bool unfolded = open.contains(group);
        // The line's one icon: the failure's when any step's tool answered with a failure, else a check (the owner,
        // 2026-12-20: a group with a failed step never shows a tick). The count names how many steps there are.
        bool failed = false;
        for (auto step = i; step < end && !failed; ++step) failed = failedStep(rows.at(step).toObject());
        const QJsonArray icons{failed ? QStringLiteral("failed") : QStringLiteral("success")};
        shown.append(QJsonObject{{"id", unfolded ? QString(QStringLiteral("steps/") + group) : rows.at(end - 1).toObject().value("id").toString()},
            {"kind", "steps"}, {"status", "completed"}, {"text", ""}, {"number", first.value("number")},
            {"payload", QJsonObject{{"type", "ediSteps"}, {"group", group}, {"open", unfolded}, {"icons", icons},
                                    {"count", static_cast<int>(end - i)}}}});
        if (unfolded)
            for (auto step = i; step < end; ++step) {
                // An opened step shows its result in full, tables included, even when a row after the steps has them too.
                auto row = rows.at(step).toObject();
                auto payload = row.value("payload").toObject();
                if (payload.contains("opened_report_tables")) {
                    payload["report_tables"] = payload.take("opened_report_tables");
                    row["payload"] = payload;
                }
                shown.append(row);
            }
        i = end;
    }
    return shown;
}
} // namespace edi_app::assistant_presentation
