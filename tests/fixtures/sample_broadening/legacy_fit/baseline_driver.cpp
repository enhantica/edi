// SPDX-License-Identifier: BSD-3-Clause
// Link against the two historical static libraries declared in source.json.
#include <exception>
#include <iomanip>
#include <iostream>
#include <limits>

#include "core/version.hpp"
#include "edi/io.hpp"
#include "edi/model.hpp"
#include "edi/version.hpp"

int main(int argc, char** argv) {
    if (argc != 2) {
        return 2;
    }
    try {
        auto project = edi::load_project(argv[1]);
        const auto result = project.fit();
        if (!result.converged || result.values.size() != 1) {
            std::cerr << "The baseline needs a converged fit with one sample size\n";
            return 1;
        }
        project.calculate();
        const auto& pattern = project.experiment().data.value();
        const auto& axis = pattern.axis();
        const auto& calculated = pattern.intensity_calc;
        if (axis.empty() || axis.size() != calculated.size()) {
            std::cerr << "The baseline needs a complete calculated pattern\n";
            return 1;
        }
        std::cout << std::setprecision(std::numeric_limits<double>::max_digits10);
        std::cout << edi::build_commit() << ' ' << crysta::build_commit() << '\n';
        std::cout << result.values.begin()->first << ' ' << result.values.begin()->second
                  << ' ' << result.reduced_chi_square << '\n';
        for (std::size_t row = 0; row < axis.size(); ++row) {
            std::cout << axis[row] << '\t' << calculated[row] << '\n';
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
