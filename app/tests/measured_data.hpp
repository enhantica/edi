// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <stdexcept>

#include "edi/model.hpp"

// The experiment's data. A test that reads them where there are none stops there, by name.
inline const edi::PdDataBase& data_of(const edi::ExperimentBase& experiment) {
    if (!experiment.data) throw std::logic_error("the experiment has no data");
    return *experiment.data;
}
