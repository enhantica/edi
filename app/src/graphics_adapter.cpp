// SPDX-License-Identifier: BSD-3-Clause
#include "graphics_adapter.hpp"

#ifdef Q_OS_WIN
#include <d3d11.h>
#include <dxgi.h>

#include <iterator>
#endif

namespace edi_app {

#ifdef Q_OS_WIN
namespace {

QString feature_level_name(D3D_FEATURE_LEVEL level) {
    return QStringLiteral("%1_%2").arg((level >> 12) & 0xf).arg((level >> 8) & 0xf);
}

}  // namespace

QString direct3d_adapter_details() {
    IDXGIFactory1* factory = nullptr;
    if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) return {};
    bool index_set = false;
    const int wanted = qEnvironmentVariableIntValue("QT_D3D_ADAPTER_INDEX", &index_set);
    const bool software = qEnvironmentVariableIntValue("QSG_RHI_PREFER_SOFTWARE_RENDERER") != 0;
    IDXGIAdapter1* chosen = nullptr;
    IDXGIAdapter1* adapter = nullptr;
    for (UINT i = 0; chosen == nullptr && factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
        DXGI_ADAPTER_DESC1 desc{};
        adapter->GetDesc1(&desc);
        const bool is_software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) != 0;
        if (index_set ? int(i) == wanted : !software || is_software) chosen = adapter;
        else adapter->Release();
    }
    factory->Release();
    if (chosen == nullptr) return {};
    DXGI_ADAPTER_DESC1 desc{};
    chosen->GetDesc1(&desc);
    QString details = QStringLiteral("adapter ") + QString::fromWCharArray(desc.Description);
    // The user-mode driver's version, as Device Manager shows it.
    LARGE_INTEGER version{};
    if (SUCCEEDED(chosen->CheckInterfaceSupport(__uuidof(IDXGIDevice), &version))) {
        const auto part = [&](int shift) { return QString::number((version.QuadPart >> shift) & 0xffff); };
        details += QStringLiteral(", driver ") + part(48) + u'.' + part(32) + u'.' + part(16) + u'.' + part(0);
    }
    // Asking for no device returns the level a device on this adapter would get.
    const D3D_FEATURE_LEVEL levels[]{D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1,
                                     D3D_FEATURE_LEVEL_10_0, D3D_FEATURE_LEVEL_9_3,  D3D_FEATURE_LEVEL_9_2,
                                     D3D_FEATURE_LEVEL_9_1};
    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_9_1;
    const auto ask = [&](UINT first) {
        return SUCCEEDED(D3D11CreateDevice(chosen, D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, levels + first,
                                           UINT(std::size(levels)) - first, D3D11_SDK_VERSION, nullptr, &level, nullptr));
    };
    // A runtime without Direct3D 11.1 refuses a list that names 11_1.
    if (ask(0) || ask(1)) {
        details += QStringLiteral(", feature level ") + feature_level_name(level);
    }
    chosen->Release();
    return details;
}
#else
QString direct3d_adapter_details() { return {}; }
#endif

}  // namespace edi_app
