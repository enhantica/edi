#pragma once

namespace edi {
struct ParametricIterate;
}
namespace edi_app {
class ProjectViewModel;
}

void scan_contract_iterate(edi_app::ProjectViewModel& view, const edi::ParametricIterate& iterate);

// Only the live-chart actor requests this delivery window on the real fit worker.
void scan_contract_admit_joint_frame(int iteration);
void scan_contract_hold_joint_frame(int iteration);
