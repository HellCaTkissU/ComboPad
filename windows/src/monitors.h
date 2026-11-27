#pragma once
#include <windows.h>

#include <string>
#include <vector>

struct MonitorInfo {
    RECT rc{};            // в физических пикселях
    std::wstring device;  // \\.\DISPLAY1 — стабильный идентификатор для настроек
    std::wstring label;   // «Монитор 1 — DELL U2720Q (3840×2160, основной)» — для iPad и журнала
    std::wstring labelEn; // «Monitor 1 — DELL U2720Q (3840×2160, primary)»
    std::wstring name;    // «DELL U2720Q» (может быть пустым)
    bool primary = false;

    // Название на языке программы (меню у часов, уведомления).
    const std::wstring& shown() const;
};

std::vector<MonitorInfo> enumMonitors();
RECT virtualDesktopRect();
