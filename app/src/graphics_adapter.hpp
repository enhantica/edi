// SPDX-License-Identifier: BSD-3-Clause
#ifndef EDI_APP_GRAPHICS_ADAPTER_HPP
#define EDI_APP_GRAPHICS_ADAPTER_HPP

#include <QString>

namespace edi_app {

// On Windows, the Direct3D adapter Qt Quick will draw with, as Qt picks it (QT_D3D_ADAPTER_INDEX, or the first
// software adapter when QSG_RHI_PREFER_SOFTWARE_RENDERER is set, else the first one): its name, its driver version
// and the highest Direct3D 11 feature level it gives, so a run log names the GPU a drawing problem came from.
// Empty elsewhere and when the adapter cannot be read.
QString direct3d_adapter_details();

}  // namespace edi_app

#endif  // EDI_APP_GRAPHICS_ADAPTER_HPP
