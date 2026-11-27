#include "monitors.h"

#include "lang.h"

namespace {

// Понятное имя монитора («DELL U2720Q») по имени GDI-устройства (\\.\DISPLAY1).
std::wstring friendlyName(const std::wstring& gdiName) {
    UINT32 pathCount = 0, modeCount = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &pathCount, &modeCount) != ERROR_SUCCESS) return {};
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(pathCount);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(modeCount);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &pathCount, paths.data(), &modeCount, modes.data(), nullptr) !=
        ERROR_SUCCESS)
        return {};
    for (UINT32 i = 0; i < pathCount; ++i) {
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof src;
        src.header.adapterId = paths[i].sourceInfo.adapterId;
        src.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) continue;
        if (gdiName != src.viewGdiDeviceName) continue;

        DISPLAYCONFIG_TARGET_DEVICE_NAME tgt{};
        tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgt.header.size = sizeof tgt;
        tgt.header.adapterId = paths[i].targetInfo.adapterId;
        tgt.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tgt.header) == ERROR_SUCCESS && tgt.monitorFriendlyDeviceName[0])
            return tgt.monitorFriendlyDeviceName;
    }
    return {};
}

BOOL CALLBACK collect(HMONITOR mon, HDC, LPRECT, LPARAM param) {
    auto* out = reinterpret_cast<std::vector<MonitorInfo>*>(param);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(mon, &mi)) return TRUE;
    MonitorInfo m;
    m.rc = mi.rcMonitor;
    m.device = mi.szDevice;
    m.primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    out->push_back(m);
    return TRUE;
}

}  // namespace

std::vector<MonitorInfo> enumMonitors() {
    std::vector<MonitorInfo> list;
    EnumDisplayMonitors(nullptr, nullptr, collect, reinterpret_cast<LPARAM>(&list));
    for (size_t i = 0; i < list.size(); ++i) {
        MonitorInfo& m = list[i];
        const long w = m.rc.right - m.rc.left;
        const long h = m.rc.bottom - m.rc.top;
        std::wstring friendly = friendlyName(m.device);
        m.name = friendly;
        const std::wstring rest = (friendly.empty() ? L"" : L" — " + friendly) + L" (" + std::to_wstring(w) + L"×" +
                                  std::to_wstring(h);
        m.label = L"Монитор " + std::to_wstring(i + 1) + rest + (m.primary ? L", основной)" : L")");
        m.labelEn = L"Monitor " + std::to_wstring(i + 1) + rest + (m.primary ? L", primary)" : L")");
    }
    return list;
}

RECT virtualDesktopRect() {
    RECT rc;
    rc.left = GetSystemMetrics(SM_XVIRTUALSCREEN);
    rc.top = GetSystemMetrics(SM_YVIRTUALSCREEN);
    rc.right = rc.left + GetSystemMetrics(SM_CXVIRTUALSCREEN);
    rc.bottom = rc.top + GetSystemMetrics(SM_CYVIRTUALSCREEN);
    return rc;
}

const std::wstring& MonitorInfo::shown() const { return lang::english() ? labelEn : label; }
