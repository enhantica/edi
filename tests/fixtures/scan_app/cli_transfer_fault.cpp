#include <cstdlib>
#include <stdexcept>

#include "scan_contract_fit_sink.hpp"

void scan_contract_fit_data(const std::vector<double>&, const std::vector<double>&,
                            const std::vector<double>&) {}
void scan_contract_admit_joint_frame(int) {}
void scan_contract_hold_joint_frame(int) {}

void scan_contract_before_scan_transfer() {
    if (std::getenv("EDI_TEST_FAIL_SCAN_TRANSFER") != nullptr) throw std::runtime_error("fixture transfer failure");
}
