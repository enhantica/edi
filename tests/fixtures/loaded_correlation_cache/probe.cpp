#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <memory>
#include <optional>
#include <string>

#include "correlation_view_model.hpp"
#include "edi/fit_reading.hpp"
#include "edi/io.hpp"
#include "../../../app/src/neutral_formats.hpp"

namespace {
int reads = 0;
}
namespace edi_app {
double observed_correlation_value(const edi::FitParameterCorrelation& row) {
    ++reads;
    return row.correlation.get();
}
}  // namespace edi_app

// The private source copy counts numeric reads without changing their values.
#include "../../../app/src/correlation_view_model.cpp"

namespace {
using Row = edi::FitParameterCorrelation;
using Rows = std::vector<std::shared_ptr<Row>>;

void define(Row& row, const char* id, const char* left, const char* right, double value) {
    row.id = id;
    row.source_kind = "deterministic";
    row.parameter_unique_name_i = left;
    row.parameter_unique_name_j = right;
    row.correlation = value;
}

QJsonObject snapshot(edi_app::CorrelationViewModel& view, const Rows& rows, bool admitted) {
    view.setLevel(0);
    view.setMaxParameters(64);
    QJsonArray labels, cells, pointers, writes;
    const auto names = view.labels();
    const auto values = view.values();
    for (const auto& name : names) labels.append(name);
    for (int i = 0; i < names.size(); ++i) {
        for (int j = 0; j < i; ++j) {
            const double value = values.at(i * names.size() + j);
            if (std::isfinite(value)) {
                const auto ends = std::minmax(names[i], names[j]);
                cells.append(QJsonObject{{"left", ends.first}, {"right", ends.second}, {"value", value}});
            }
        }
    }
    for (const auto& row : rows) {
        pointers.append(QString::number(reinterpret_cast<std::uintptr_t>(row.get())));
        writes.append(QString::number(row->correlation.written()));
    }
    return {{"reads", reads}, {"available", view.available()}, {"labels", labels},
            {"cells", cells}, {"pointers", pointers}, {"writes", writes}, {"admitted", admitted}};
}

QJsonObject run(const std::string& channel, const std::string& scenario) {
    auto owner = std::make_shared<std::array<Row, 3>>();
    define(owner->at(0), "first", "bank.background.base.coef", "bank.background.ramp.coef", 0.50);
    define(owner->at(1), "second", "bank.background.base.coef", "bank.background.curve.coef", -0.25);
    define(owner->at(2), "third", "bank.background.ramp.coef", "bank.background.curve.coef", 0.125);
    auto first = std::shared_ptr<Row>(owner, &owner->at(0));
    auto second = std::shared_ptr<Row>(owner, &owner->at(1));
    auto third = std::shared_ptr<Row>(owner, &owner->at(2));
    edi::Project project;
    project.experiment().name = "bank";
    project.fit_result.result_kind = "deterministic";
    // Every fit and every opened project says what was fitted.
    project.fit_result.scope = "single";
    edi_app::CorrelationViewModel view(nullptr);
    QJsonArray frames;
    const auto publish = [&](const Rows& rows, const std::string& file = "first.xy", int experiment = 0) {
        project.fit_result.correlations.assign(rows);
        bool admitted = project.fit_result.correlations.size() == rows.size();
        std::vector<std::shared_ptr<const Row>> input;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& row = project.fit_result.correlations[i];
            admitted = admitted && row.get() == rows[i].get();
            input.push_back(row);
        }
        if (channel == "rows") view.setRows(file, input);
        else view.setRecord(project, experiment, true);
        frames.append(snapshot(view, rows, admitted));
    };
    if (scenario == "alias-reorder") {
        publish({first, second});
        publish({second, first});
    } else if (scenario == "tail-alias-replace") {
        publish({first, second});
        publish({first, third});
    } else if (scenario == "second-coefficient-write") {
        publish({first, second});
        second->correlation = 0.125;
        publish({first, second});
    } else if (scenario == "file-switch" && channel == "record") {
        project.experiments.push_back(std::make_shared<edi::BraggPdExperiment>());
        project.experiments.back()->name = "other";
        project.fit_result.scope = "joint";
        second->parameter_unique_name_i = "other.background.base.coef";
        second->parameter_unique_name_j = "other.background.ramp.coef";
        publish({first, second}, "", 0);
        publish({first, second}, "", 1);
        publish({first, second}, "", 0);
    } else {
        publish({first});
        if (scenario == "repeat") {
            publish({first});
            publish({first});
        } else if (scenario == "name-rename") {
            first->parameter_unique_name_i = "renamed.background.base.coef";
            first->parameter_unique_name_j = "renamed.background.ramp.coef";
            publish({first});
        } else if (scenario == "coefficient-write" || scenario == "same-value-write") {
            first->correlation = scenario == "coefficient-write" ? -.25 : .5;
            publish({first});
        } else if (scenario == "alias-replace") {
            publish({second});
        } else if (scenario == "owner-replace") {
            project.fit_result.correlations.clear();
            std::destroy_at(first.get());
            std::construct_at(first.get());
            define(*first, "first", "bank.background.base.coef", "bank.background.ramp.coef", -0.875);
            publish({first});
        } else if (scenario == "replace-undo") {
            auto replacement = std::make_shared<Row>(*second);
            publish({replacement});
            publish({first});
        } else if (scenario == "clear-undo" || scenario == "clear-write-undo") {
            publish({});
            if (scenario == "clear-write-undo") first->correlation = -0.25;
            publish({first});
        } else if (scenario == "file-switch") {
            publish({second}, "second.xy");
            publish({first});
        } else throw std::runtime_error("unknown loaded-cache observation scenario");
    }
    return {{"sameOwner", !first.owner_before(second) && !second.owner_before(first) &&
                          !first.owner_before(third) && !third.owner_before(first)},
            {"frames", frames}};
}

QJsonValue number(const std::optional<double>& value) { return value ? QJsonValue(*value) : QJsonValue(); }

// A saved project as the app opens it: the matrix and the fit numbers shown for each experiment.
QJsonObject saved(const std::string& folder) {
    const edi::Project project = edi::load_project(folder);
    edi_app::CorrelationViewModel view(nullptr);
    QJsonArray experiments;
    for (std::size_t i = 0; i < project.experiments.size(); ++i) {
        view.setRecord(project, static_cast<int>(i), true);
        QJsonObject shown = snapshot(view, {}, true);
        const edi::FitReading fit = edi::experiment_fit(project, i);
        shown["name"] = QString::fromStdString(project.experiments[i]->name.value());
        shown["held"] = fit.held();
        shown["exit_reason"] = QString::fromStdString(fit.exit_reason);
        shown["reduced_chi_square"] = number(fit.reduced_chi_square);
        shown["prof_wr_factor"] = number(fit.prof_wr_factor);
        shown["n_data_points"] = fit.n_data_points ? QJsonValue(*fit.n_data_points) : QJsonValue();
        experiments.append(shown);
    }
    return {{"scope", QString::fromStdString(project.fit_result.scope)}, {"experiments", experiments}};
}
}  // namespace

int main(int argc, char** argv) {
    QCoreApplication application(argc, argv);
    edi_app::use_neutral_formats();
    if (argc != 3) return 2;
    try {
        const std::string channel = argv[1];
        std::cout << QJsonDocument(channel == "saved" ? saved(argv[2]) : run(channel, argv[2])).toJson(QJsonDocument::Compact).constData() << '\n';
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
