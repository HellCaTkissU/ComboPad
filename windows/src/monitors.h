#pragma once
#include <windows.h>

#include <string>
#include <vector>

struct MonitorInfo {
    RECT rc{};            // в физических пикселях
    std::wstring device;  // \\.\DISPLAY1 — стабильный идентификатор для настроек
    std::wstring label;   // «Монитор 1 — DELL U2720Q (3840×2160, основной)»
    std::wstring name;    // «DELL U2720Q» (может быть пустым)
    bool primary = false;
};

std::vector<MonitorInfo> enumMonitors();
RECT virtualDesktopRect();
