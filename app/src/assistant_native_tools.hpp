// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <optional>
#include <string>
#include <vector>
#include "edi/edit.hpp"
#include "edi/fit_sequence.hpp"
namespace edi_app {
// These concrete actions form the default official-agent advertisement.
// Strict compatibility dispatch is separate from this names/specification list.
// Names-only discovery never constructs registry-backed schemas.
QJsonArray assistant_native_tool_names();
// Callback-free preflight over borrowed registered tokens. Caller reserves this
// simultaneous preparation role before building the full catalogue. No cache.
quint64 assistant_native_tool_specs_preparation_bytes();
QJsonArray assistant_native_tool_specs();
bool assistant_native_tool(const QString& name);
QString assistant_native_purpose(const QJsonObject& arguments, const QString& action = {});
QString assistant_native_description(const QString& action, const QString& code = {});
// The text of one data-read step from its history row; see the definition.
QString assistant_native_detail(const QJsonObject& row);
std::optional<edi::Edit> assistant_native_edit(edi::Project& project, const QString& name, const QJsonObject& arguments, std::vector<std::pair<std::string, bool>>& beforeFlags);
struct NativeBackgroundInput { edi::ExperimentBase* experiment = nullptr; edi::BackgroundPointInput input; bool names=false; };
NativeBackgroundInput assistant_native_background(edi::Project&, const QJsonObject&);
void assistant_native_arguments(const QString& name, const QJsonObject& arguments);
// run_fit_sequence's scope and givens as the core reads them (edi ADR-0124); refuses a malformed one.
edi::FitSequenceOptions assistant_fit_sequence_options(const QJsonObject& arguments);
// The relations a standard fit's accepted state holds that `live` lacks, as an add_relations batch (aliases by path,
// constraints as they are), so Show actions can add them on the Aliases and Constraints pages. Both arrays are empty
// when there is none. Throws std::invalid_argument for an alias whose parameter `live` does not have.
QJsonObject assistant_sequence_relations(const edi::Project& accepted, edi::Project& live);
// The edit_relation calls that bring the project's own constraint rows to the state the accepted sequence left them
// in (a tie the release stage disabled), one per row whose enabled flag differs.
QJsonArray assistant_sequence_relation_edits(const edi::Project& accepted, const edi::Project& live);
/// The catalogue of a Codex `thread/start` (its `dynamicTools`) as MCP tools for edi's tool server, plus
/// `request_user_input`. A root oneOf, anyOf or allOf becomes one object schema. Throws when a description
/// is longer than 4096 characters or an entry is malformed.
QJsonArray assistant_native_mcp_tools(const QJsonArray& dynamicTools);
} // namespace edi_app
