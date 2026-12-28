// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <array>
#include <QString>
#include <QObject>
#include <QString>
#include <stdexcept>
#include <string_view>
namespace edi_app {
inline constexpr std::array<const char*,19> action_errors{{"project_required","input_required","input_unavailable","unsupported_input","target_unavailable","data_already_present","type_locked","unsupported_type","reader_refused","operation_superseded","control_unavailable","invalid_range","purpose_too_long","workflow_page_unavailable","main_sidebar_unavailable","extra_sidebar_unavailable","control_delivery_unconfirmed","control_commit_unconfirmed","manual_input_pending"}};
inline constexpr std::array<const char*,19> action_fields{{"project","file_id","experiment","axis","token","offset","max_bytes","structure","atom","field","value","region","relation","phase","purpose","parameter","background","fit","start"}};
enum class ControlCause { None, Unavailable, WorkflowPage, MainSidebar, ExtraSidebar, Delivery, Commit, ManualInput, Superseded };
enum class ControlField { None, Parameter, Background, Relation, Project, Structure, Experiment, Phase, File, Fit };
inline constexpr const char* control_error(ControlCause cause) noexcept {
    switch(cause) {
    case ControlCause::Unavailable:return action_errors[10];
    case ControlCause::WorkflowPage:return action_errors[13];
    case ControlCause::MainSidebar:return action_errors[14];
    case ControlCause::ExtraSidebar:return action_errors[15];
    case ControlCause::Delivery:return action_errors[16];
    case ControlCause::Commit:return action_errors[17];
    case ControlCause::ManualInput:return action_errors[18];
    case ControlCause::Superseded:return action_errors[9];
    case ControlCause::None:return nullptr;
    }
    return nullptr;
}
inline constexpr const char* control_field(ControlField field) noexcept {
    switch(field) {
    case ControlField::Parameter:return action_fields[15];
    case ControlField::Background:return action_fields[16];
    case ControlField::Relation:return action_fields[12];
    case ControlField::Project:return action_fields[0];
    case ControlField::Structure:return action_fields[7];
    case ControlField::Experiment:return action_fields[2];
    case ControlField::Phase:return action_fields[13];
    case ControlField::File:return action_fields[1];
    case ControlField::Fit:return action_fields[17];
    case ControlField::None:return nullptr;
    }
    return nullptr;
}
struct ControlDiagnostic {
    ControlCause cause=ControlCause::None;
    ControlField field=ControlField::None;
    explicit constexpr operator bool() const noexcept {return control_error(cause) && control_field(field);}
    void latch(ControlCause first,ControlField target) noexcept {
        if(!*this && control_error(first) && control_field(target)){cause=first;field=target;}
    }
};
class ControlInputRefusal final : public std::exception {
public:
    ControlInputRefusal(ControlCause cause,const char* message) noexcept:cause(cause),message_(message){}
    const char* what() const noexcept override{return message_;}
    const ControlCause cause;
private:
    const char* message_;
};
class ActionRefusal final : public std::invalid_argument {
public:
    ActionRefusal(const char* error,const char* field,const char* reason=nullptr,QString details={})
        :std::invalid_argument("The original app action was refused"),error(error),field(field),reason(reason),details(std::move(details)){}
    // The reason in the user's words: the translated reason, then the details.
    QString message() const { QString text=reason?QObject::tr(reason):QString(); if(!details.isEmpty())text+=(text.isEmpty()?"":" ")+details; return text; }
    const char* const error;
    const char* const field;
    const char* const reason;  // in plain words, marked for QObject's translation, or none
    const QString details;  // what the reason names (the attached files a refused file_id can be chosen from), or none
};
inline bool structure_app_action(const QString& name) {
    return name=="create_structure" || name=="edit_structure" || name=="edit_atom";
}
inline bool individual_app_action(const QString& name) {
    return name=="edit_experiment" || structure_app_action(name) || name=="load_structure" || name=="create_experiment" || name=="set_experiment_type" || name=="load_data";
}
} // namespace edi_app
