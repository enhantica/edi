// SPDX-License-Identifier: BSD-3-Clause
#include <QCoreApplication>
#include <QVariantList>
#include <QtNumeric>
#include <QtQml/qqml.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

#include "edi/model.hpp"
#include "experiment_models.hpp"

namespace {

edi::ComputedColumn<double> column(std::vector<double> values) {
    return edi::ComputedColumn<double>(std::make_shared<const std::vector<double>>(std::move(values)));
}

edi::ComputedColumn<std::int32_t> indices(std::vector<std::int32_t> values) {
    return edi::ComputedColumn<std::int32_t>(std::make_shared<const std::vector<std::int32_t>>(std::move(values)));
}

// A reflection model with the experiment and the project it reads. The project does not hold the experiment, so the
// model selects the reflections by the cutoff on their own F².
struct Case : QObject {
    Case(const edi::ReflnDataBase& reflections, std::optional<double> cutoff, QObject* parent) : QObject(parent) {
        experiment.reflections = reflections;
        project.refine_ls_threshold_sigma = cutoff;
        model = new edi_app::SingleCrystalReflectionModel(experiment, project, this);
    }

    edi::Project project;
    edi::ExperimentBase experiment;
    edi_app::SingleCrystalReflectionModel* model = nullptr;
};

}  // namespace

// Reflection models over a few reflections written by hand.
class SingleCrystalPointCases : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    // Five measured reflections; a cutoff of zero or less is no cutoff.
    Q_INVOKABLE QObject* measured(double cutoff) {
        edi::ReflnDataBase reflections;
        reflections.index_h = std::vector<std::int32_t>{1, 0, 2, 1, 3};
        reflections.index_k = std::vector<std::int32_t>{0, -2, 1, 1, 0};
        reflections.index_l = std::vector<std::int32_t>{0, 1, 3, 1, 0};
        reflections.intensity_meas = std::vector<double>{4.0, 9.0, 0.0, -1.0, 1.0};
        reflections.intensity_meas_su = std::vector<double>{5.0, 7.0, 4.0, 9.0, 0.0};
        reflections.wavelength = std::vector<double>{1.5, 0.8, qQNaN(), 2.5, 1.0};
        reflections.d_spacing = column({5.0, 4.0, 2.5, 2.0, 1.0});
        reflections.sin_theta_over_lambda = column({0.1, 0.125, 0.2, 0.25, 0.5});
        return (new Case(reflections, cutoff > 0.0 ? std::optional<double>(cutoff) : std::nullopt, this))->model;
    }

    // No measured reflection, and two that a calculation generated.
    Q_INVOKABLE QObject* generated() {
        edi::ReflnDataBase reflections;
        reflections.generated_index_h = indices({1, 0});
        reflections.generated_index_k = indices({0, 2});
        reflections.generated_index_l = indices({0, -1});
        reflections.d_spacing = column({4.0, 2.0});
        reflections.sin_theta_over_lambda = column({0.125, 0.25});
        return (new Case(reflections, std::nullopt, this))->model;
    }

    // Shows these calculated F² as a running fit does.
    Q_INVOKABLE void showFrame(QObject* object, const QVariantList& calculated) const {
        auto values = std::make_shared<std::vector<double>>();
        for (const QVariant& value : calculated) {
            values->push_back(value.toDouble());
        }
        qobject_cast<edi_app::SingleCrystalReflectionModel*>(object)->showFrame(std::move(values));
    }

    // Draws the chart's points alone, as a held slider does.
    Q_INVOKABLE void syncChart(QObject* object) const {
        qobject_cast<edi_app::SingleCrystalReflectionModel*>(object)->syncChart();
    }
};

static void register_single_crystal_point_cases() {
    qmlRegisterSingletonType<SingleCrystalPointCases>(
        "SingleCrystalPointTests", 1, 0, "PointCases",
        [](QQmlEngine*, QJSEngine*) -> QObject* { return new SingleCrystalPointCases; });
}
Q_COREAPP_STARTUP_FUNCTION(register_single_crystal_point_cases)
#include "test_single_crystal_points.moc"
