#include "lang.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <vector>

namespace lang {
namespace {

std::atomic<int> g_setting{static_cast<int>(Setting::System)};
std::atomic<bool> g_english{false};
std::atomic<bool> g_resolved{false};

bool resolve(Setting s) {
    if (s == Setting::Ru) return false;
    if (s == Setting::En) return true;
    return !systemPrefersRussian();
}

}  // namespace

bool systemPrefersRussian() {
    // Список языков интерфейса по порядку: «ru-RU\0en-US\0\0». Решает тот, что раньше.
    ULONG count = 0, size = 0;
    if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, nullptr, &size) && size > 0) {
        std::vector<wchar_t> buf(size);
        if (GetUserPreferredUILanguages(MUI_LANGUAGE_NAME, &count, buf.data(), &size)) {
            for (const wchar_t* p = buf.data(); *p; p += wcslen(p) + 1) {
                if (_wcsnicmp(p, L"ru", 2) == 0) return true;
                if (_wcsnicmp(p, L"en", 2) == 0) return false;
            }
        }
    }
    return PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_RUSSIAN;
}

void set(Setting s) {
    g_setting = static_cast<int>(s);
    g_english = resolve(s);
    g_resolved = true;
}

Setting setting() { return static_cast<Setting>(g_setting.load()); }

const char* settingCode() {
    switch (setting()) {
        case Setting::Ru: return "ru";
        case Setting::En: return "en";
        default: return "system";
    }
}

bool parseSetting(const std::string& code, Setting& out) {
    if (code == "system") out = Setting::System;
    else if (code == "ru") out = Setting::Ru;
    else if (code == "en") out = Setting::En;
    else return false;
    return true;
}

bool english() {
    if (!g_resolved) set(setting());
    return g_english;
}

const char* code() { return english() ? "en" : "ru"; }

std::string fromRu(const std::string& ru) {
    if (!english() || ru.empty()) return ru;
    // Длинные фразы раньше коротких: «в системе нет кодировщика…» раньше «кодировщик».
    static const std::vector<std::pair<std::string, std::string>> phrases = [] {
        std::vector<std::pair<std::string, std::string>> v = {
            // второй монитор (vdisplay.cpp)
            {"На ПК не установлен драйвер второго монитора Parsec VDD. Окно ComboPad на ПК → «Второй монитор».",
             "The Parsec VDD second-monitor driver is not installed on the PC. ComboPad window on the PC → "
             "“Second monitor”."},
            {"Драйвер Parsec VDD отключён в диспетчере устройств Windows — включите его.",
             "The Parsec VDD driver is disabled in Windows Device Manager — enable it."},
            {"Драйвер Parsec VDD установлен — перезагрузите ПК.", "The Parsec VDD driver is installed — restart the PC."},
            {"Драйвер Parsec VDD работает с ошибкой — переустановите его.",
             "The Parsec VDD driver is not working properly — reinstall it."},
            {"Подключаю второй монитор…", "Connecting the second monitor…"},
            {"Нет доступа к драйверу Parsec VDD (ошибка ", "No access to the Parsec VDD driver (error "},
            {" Запустите ComboPad на ПК от имени администратора.", " Run ComboPad on the PC as administrator."},
            {"Windows не подключила виртуальный монитор. Попробуйте переподключить iPad.",
             "Windows did not attach the virtual monitor. Try reconnecting the iPad."},
            {"Добавляю разрешение iPad в драйвер — подтвердите запрос Windows на ПК",
             "Adding the iPad resolution to the driver — confirm the Windows prompt on the PC"},
            {"Windows не подключила виртуальный монитор после настройки.",
             "Windows did not attach the virtual monitor after setup."},
            // захват экрана (capture.cpp, capture.h)
            {"монитор не найден среди выходов видеокарт", "the monitor was not found among the graphics card outputs"},
            {"нет DXGI", "no DXGI"},
            {"нет IDXGIOutput1", "no IDXGIOutput1"},
            {" (защищённый рабочий стол или нет прав)", " (secure desktop or no permission)"},
            {" (не поддерживается этим драйвером или сеансом)", " (not supported by this driver or session)"},
            {" (слишком много программ захватывают экран)", " (too many apps are capturing the screen)"},
            {"пустая область экрана", "empty screen area"},
            {"GDI: не удалось создать буфер", "GDI: could not create a buffer"},
            {"Тестовая картинка", "Test pattern"},
            // кодировщик (encoder.cpp)
            {"в системе нет кодировщика H.264 (для Windows N установите Media Feature Pack)",
             "there is no H.264 encoder on this system (on Windows N, install the Media Feature Pack)"},
            {"кодировщик", "encoder"},
        };
        std::stable_sort(v.begin(), v.end(), [](const auto& a, const auto& b) { return a.first.size() > b.first.size(); });
        return v;
    }();
    std::string s = ru;
    for (const auto& [from, to] : phrases) {
        for (size_t pos = s.find(from); pos != std::string::npos; pos = s.find(from, pos + to.size()))
            s.replace(pos, from.size(), to);
    }
    return s;
}

}  // namespace lang
