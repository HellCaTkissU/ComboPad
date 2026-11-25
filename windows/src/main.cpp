// ComboPad для Windows: значок в области уведомлений, связь с iPad и виртуальное перо.
//
// Параметры командной строки (для проверки и запасных вариантов):
//   --console                консоль с журналом
//   --dry-run                ничего не вводить в Windows, только писать в журнал
//   --tcp HOST[:PORT]        подключаться к iPad по сети (Wi-Fi), а не по кабелю
//   --usbmux-port N          порт службы Apple Mobile Device (по умолчанию 27015)
//   --device-port N          порт приложения на iPad (по умолчанию 47800)
//   --feedback default|indirect|none   визуальный отклик Windows на перо
//   --invert-tilt-x / --invert-tilt-y  если наклон кисти работает «зеркально»
//   --exit-after N           выйти через N секунд (для автоматических проверок)
//   --video-selftest N       проверить захват и кодирование видео на N кадрах и выйти

#include <winsock2.h>
#include <windows.h>
#include <mfapi.h>
#include <shellapi.h>

#include <atomic>
#include <cwctype>
#include <string>
#include <thread>
#include <vector>

#include "capture.h"
#include "crypto.h"
#include "log.h"
#include "monitors.h"
#include "net.h"
#include "session.h"
#include "tray_icon.h"
#include "vdisplay.h"
#include "video.h"

namespace {

constexpr wchar_t kAppName[] = L"ComboPad";
constexpr char kVersion[] = "1.1.0";
constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_LINK = WM_APP + 2;
constexpr UINT kTrayId = 1;
constexpr UINT_PTR kExitTimer = 1;
constexpr wchar_t kRegKey[] = L"Software\\ComboPad";

enum : UINT {
    IDM_EXIT = 100,
    IDM_OPENLOG,
    IDM_ABOUT,
    IDM_VIDEOTEST,
    IDM_VDDDRIVER,
    IDM_WIFI_AUTO,
    IDM_WIFI_FORGET,
    IDM_AUTOSTART,
    IDM_ALLMON = 199,
    IDM_MON_BASE = 200,
    IDM_MON_LAST = 299
};
enum IconIndex { IconWaiting = 0, IconConnected = 1, IconProblem = 2 };

struct App {
    Options opt;
    Session session;
    HWND wnd = nullptr;
    UINT taskbarCreated = 0;
    std::vector<MonitorInfo> monitors;
    std::wstring targetSetting;    // "" — основной монитор, "*" — все мониторы, иначе \\.\DISPLAYn
    std::wstring effectiveDevice;  // какой монитор реально выбран
    HICON icons[3]{};
    LinkState shownState = LinkState::Starting;
    bool wasConnected = false;
    int exitAfterSec = 0;
    int selfTestFrames = 0;
    std::atomic<bool> selfTestRunning{false};
    std::wstring vddModes;  // --vdd-modes: служебный запуск с правами администратора
    bool vddCheck = false;  // --vdd-check: состояние драйвера и выбор режима, в журнал
    bool forgetPairing = false;  // --forget-pairing: забыть привязку iPad для Wi-Fi
};
App g;

// ---------------------------------------------------------------- автозапуск

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring exePath() {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    return path;
}

bool autostartEnabled() {
    wchar_t buf[MAX_PATH * 2 + 8] = {};
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"ComboPad", RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return false;
    std::wstring v = buf;
    if (!v.empty() && v.front() == L'"') v = v.substr(1, v.find(L'"', 1) - 1);
    return _wcsicmp(v.c_str(), exePath().c_str()) == 0;
}

void setAutostart(bool on) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        const std::wstring cmd = L"\"" + exePath() + L"\"";
        RegSetValueExW(k, L"ComboPad", 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                       static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
    } else {
        RegDeleteValueW(k, L"ComboPad");
    }
    RegCloseKey(k);
}

std::wstring selfTestFile() {
    std::wstring dir = logx::path();
    const size_t slash = dir.find_last_of(L'\\');
    if (slash != std::wstring::npos) dir.resize(slash);
    return dir + L"\\selftest.h264";
}

std::wstring loadSetting(const wchar_t* name) {
    wchar_t buf[512];
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, kRegKey, name, RRF_RT_REG_SZ, nullptr, buf, &size) == ERROR_SUCCESS)
        return buf;
    return {};
}

void saveSetting(const wchar_t* name, const std::wstring& value) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRegKey, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key, nullptr) !=
        ERROR_SUCCESS)
        return;
    RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()),
                   static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
}

void applyTarget() {
    g.monitors = enumMonitors();
    RECT rc{};
    std::wstring label;
    g.effectiveDevice.clear();
    if (g.targetSetting == L"*") {
        rc = virtualDesktopRect();
        label = L"Все мониторы";
    } else {
        const MonitorInfo* m = nullptr;
        for (const auto& x : g.monitors)
            if (!g.targetSetting.empty() && x.device == g.targetSetting) m = &x;
        if (!m)
            for (const auto& x : g.monitors)
                if (x.primary) m = &x;
        if (!m && !g.monitors.empty()) m = &g.monitors[0];
        if (m) {
            rc = m->rc;
            label = m->label;
            g.effectiveDevice = m->device;
        } else {
            rc = virtualDesktopRect();
            label = L"Экран";
        }
    }
    g.session.setTarget(rc, label, g.effectiveDevice);
    LOG("Перо управляет: %s, область (%ld,%ld)-(%ld,%ld)", logx::toUtf8(label).c_str(), rc.left, rc.top, rc.right,
        rc.bottom);
}

std::wstring stateText(LinkState s) {
    switch (s) {
        case LinkState::Starting: return L"запуск…";
        case LinkState::NoService:
            return L"нет службы Apple Mobile Device (iTunes) — для кабеля установите iTunes, "
                   L"или подключите iPad по Wi-Fi кодом";
        case LinkState::NoDevice: return L"iPad не найден. Подключите кабель и нажмите «Доверять» на iPad";
        case LinkState::AppNotRunning:
            return g.opt.tcpHost.empty() ? L"откройте ComboPad на iPad"
                                         : L"нет связи по сети. Откройте ComboPad на iPad и включите в нём Wi-Fi";
        case LinkState::NotFound:
            return L"iPad не найден: подключите кабель или откройте ComboPad на iPad в той же сети Wi-Fi";
        case LinkState::Pairing: return L"привязка iPad по Wi-Fi: сравните код на ПК и на iPad";
        case LinkState::Connecting: return L"подключение…";
        case LinkState::Connected:
            return (g.session.viaWifi() ? L"подключено по Wi-Fi: " : L"подключено: ") + g.session.peerName();
    }
    return L"";
}

int iconFor(LinkState s) {
    if (s == LinkState::Connected) return IconConnected;
    if (s == LinkState::NoService) return IconProblem;
    return IconWaiting;
}

void updateTray(bool add) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof nid;
    nid.hWnd = g.wnd;
    nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE | NIF_SHOWTIP;
    nid.uCallbackMessage = WM_TRAY;
    const LinkState st = g.session.state();
    nid.hIcon = g.icons[iconFor(st)];
    const std::wstring tip = std::wstring(kAppName) + L": " + stateText(st);
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    if (add) {
        Shell_NotifyIconW(NIM_ADD, &nid);
        nid.uVersion = NOTIFYICON_VERSION_4;
        Shell_NotifyIconW(NIM_SETVERSION, &nid);
    } else {
        Shell_NotifyIconW(NIM_MODIFY, &nid);
    }
}

void balloon(const std::wstring& title, const std::wstring& text) {
    NOTIFYICONDATAW nid{};
    nid.cbSize = sizeof nid;
    nid.hWnd = g.wnd;
    nid.uID = kTrayId;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO | NIIF_RESPECT_QUIET_TIME;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE);
    wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void onLinkChanged() {
    const LinkState st = g.session.state();
    if (st == g.shownState) return;
    g.shownState = st;
    updateTray(false);
    if (st == LinkState::Connected) {
        balloon(L"iPad подключён", L"Перо управляет: " + g.session.targetName());
        g.wasConnected = true;
    } else if (g.wasConnected && st != LinkState::Connecting) {
        std::wstring t = stateText(st);
        if (!t.empty()) t[0] = static_cast<wchar_t>(std::towupper(t[0]));
        balloon(L"iPad отключён", t);
        g.wasConnected = false;
    }
}

void showAbout() {
    std::wstring text = L"ComboPad " + logx::fromUtf8(kVersion) +
                        L"\n\niPad + Apple Pencil Pro как графический планшет.\n\n"
                        L"1. Откройте ComboPad на iPad и подключите его кабелем\n"
                        L"    или по Wi-Fi (на iPad: «Подключить ПК по Wi-Fi», затем код).\n"
                        L"2. В меню значка выберите монитор, которым управляет перо.\n"
                        L"3. Krita: Настройки → Планшет → «Windows 8+ Pointer Input».\n"
                        L"    Clip Studio Paint: Файл → Настройки → Планшет → «TabletPC».\n\n"
                        L"Журнал: " + logx::path();
    MessageBoxW(g.wnd, text.c_str(), kAppName, MB_OK | MB_ICONINFORMATION);
}

void handleCommand(UINT cmd) {
    if (cmd == IDM_EXIT) {
        DestroyWindow(g.wnd);
    } else if (cmd == IDM_OPENLOG) {
        ShellExecuteW(nullptr, L"open", logx::path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (cmd == IDM_ABOUT) {
        showAbout();
    } else if (cmd == IDM_VDDDRIVER) {
        const std::wstring status = logx::fromUtf8(VirtualDisplay::driverStatusText());
        const std::wstring text =
            L"Драйвер второго монитора Parsec VDD: " + status +
            L".\n\nОн нужен для режима «Монитор» на iPad: Windows видит iPad как настоящий второй экран.\n"
            L"Драйвер бесплатный и подписан. Рекомендуемая версия — 0.41 (стабильная).\n"
            L"Установка: скачать parsec-vdd-0.41.0.0.exe и запустить (нужны права администратора).\n\n"
            L"Открыть страницу с описанием и ссылками на загрузку?";
        if (MessageBoxW(g.wnd, text.c_str(), kAppName, MB_YESNO | MB_ICONINFORMATION) == IDYES)
            ShellExecuteW(nullptr, L"open", L"https://github.com/nomi-san/parsec-vdd", nullptr, nullptr, SW_SHOWNORMAL);
    } else if (cmd == IDM_VIDEOTEST) {
        if (g.selfTestRunning.exchange(true)) return;
        const VideoTarget target = g.session.videoTarget();
        std::thread([target] {
            const std::string report = runVideoSelfTest(target, 0, 0, 120, selfTestFile());
            LOG("Проверка видео:\n%s", report.c_str());
            const std::wstring text = L"Проверка видео (120 кадров):\n\n" + logx::fromUtf8(report);
            MessageBoxW(nullptr, text.c_str(), kAppName, MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
            g.selfTestRunning = false;
        }).detach();
    } else if (cmd == IDM_WIFI_AUTO) {
        const bool on = !g.session.wifiAuto();
        g.session.setWifiAuto(on);
        saveSetting(L"WiFi", on ? L"1" : L"0");
    } else if (cmd == IDM_WIFI_FORGET) {
        if (MessageBoxW(g.wnd,
                        L"Забыть iPad для Wi-Fi? По кабелю всё продолжит работать, а для Wi-Fi iPad нужно будет "
                        L"привязать заново: кабелем или кодом (на iPad: Настройки → «Подключить ПК по Wi-Fi»).",
                        kAppName, MB_YESNO | MB_ICONQUESTION) == IDYES) {
            crypto::forgetPairing();
            LOG("Wi-Fi: привязка iPad удалена");
        }
    } else if (cmd == IDM_AUTOSTART) {
        setAutostart(!autostartEnabled());
    } else if (cmd == IDM_ALLMON) {
        g.targetSetting = L"*";
        saveSetting(L"TargetMonitor", g.targetSetting);
        applyTarget();
    } else if (cmd >= IDM_MON_BASE && cmd <= IDM_MON_LAST) {
        const size_t i = cmd - IDM_MON_BASE;
        if (i < g.monitors.size()) {
            g.targetSetting = g.monitors[i].device;
            saveSetting(L"TargetMonitor", g.targetSetting);
            applyTarget();
        }
    }
}

void showMenu() {
    g.monitors = enumMonitors();
    HMENU menu = CreatePopupMenu();
    std::wstring status = stateText(g.session.state());
    if (!status.empty()) status[0] = static_cast<wchar_t>(std::towupper(status[0]));
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, status.c_str());
    const std::wstring vd = g.session.virtualDisplayText();
    if (!vd.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, vd.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU sub = CreatePopupMenu();
    for (size_t i = 0; i < g.monitors.size() && IDM_MON_BASE + i <= IDM_MON_LAST; ++i) {
        const bool checked = g.targetSetting != L"*" && g.monitors[i].device == g.effectiveDevice;
        AppendMenuW(sub, MF_STRING | (checked ? MF_CHECKED : 0u), IDM_MON_BASE + i, g.monitors[i].label.c_str());
    }
    AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sub, MF_STRING | (g.targetSetting == L"*" ? MF_CHECKED : 0u), IDM_ALLMON, L"Все мониторы");
    if (g.session.virtualDisplayActive()) {
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, MF_STRING | MF_GRAYED, 0, L"Сейчас перо работает на втором мониторе iPad");
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), L"Перо управляет монитором");

    // Wi-Fi
    HMENU wifi = CreatePopupMenu();
    crypto::Pairing pair;
    if (crypto::loadPairing(pair)) {
        const std::wstring info = L"iPad привязан" + (pair.lastIp.empty() ? std::wstring()
                                                       : L" (последний адрес " + logx::fromUtf8(pair.lastIp) + L")");
        AppendMenuW(wifi, MF_STRING | MF_GRAYED, 0, info.c_str());
    } else {
        AppendMenuW(wifi, MF_STRING | MF_GRAYED, 0, L"iPad не привязан. Привязать: кабелем или на iPad");
        AppendMenuW(wifi, MF_STRING | MF_GRAYED, 0, L"«Настройки → Подключить ПК по Wi-Fi» (код)");
    }
    AppendMenuW(wifi, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(wifi, MF_STRING | (g.session.wifiAuto() ? MF_CHECKED : 0u), IDM_WIFI_AUTO,
                L"Подключаться по Wi-Fi, если нет кабеля");
    AppendMenuW(wifi, MF_STRING | (pair.valid() ? 0u : MF_GRAYED), IDM_WIFI_FORGET, L"Забыть iPad…");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(wifi), L"Wi-Fi");
    AppendMenuW(menu, MF_STRING | (autostartEnabled() ? MF_CHECKED : 0u), IDM_AUTOSTART,
                L"Запускать вместе с Windows");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g.selfTestRunning ? MF_GRAYED : 0u), IDM_VIDEOTEST, L"Проверить видео");
    AppendMenuW(menu, MF_STRING, IDM_VDDDRIVER, L"Драйвер второго монитора…");
    AppendMenuW(menu, MF_STRING, IDM_OPENLOG, L"Открыть журнал");
    AppendMenuW(menu, MF_STRING, IDM_ABOUT, L"О программе");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"Выход");

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g.wnd);
    const UINT cmd = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g.wnd, nullptr));
    PostMessageW(g.wnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd) handleCommand(cmd);
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g.taskbarCreated && msg == g.taskbarCreated) {  // Проводник перезапустился — вернуть значок
        updateTray(true);
        return 0;
    }
    switch (msg) {
        case WM_TRAY:
            switch (LOWORD(lp)) {
                case WM_CONTEXTMENU:
                case NIN_SELECT:
                case NIN_KEYSELECT:
                    showMenu();
                    break;
            }
            return 0;
        case WM_LINK:
            onLinkChanged();
            return 0;
        case WM_DISPLAYCHANGE:
            applyTarget();
            return 0;
        case WM_TIMER:
            if (wp == kExitTimer) DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY: {
            NOTIFYICONDATAW nid{};
            nid.cbSize = sizeof nid;
            nid.hWnd = hwnd;
            nid.uID = kTrayId;
            Shell_NotifyIconW(NIM_DELETE, &nid);
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void parseArgs() {
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        auto next = [&]() -> std::wstring { return i + 1 < argc ? std::wstring(argv[++i]) : std::wstring(); };
        if (a == L"--console") g.opt.console = true;
        else if (a == L"--dry-run") g.opt.dryRun = true;
        else if (a == L"--tcp") {
            std::string v = logx::toUtf8(next());
            const size_t colon = v.rfind(':');
            if (colon != std::string::npos) {
                g.opt.tcpPort = static_cast<uint16_t>(std::stoi(v.substr(colon + 1)));
                v = v.substr(0, colon);
            }
            g.opt.tcpHost = v;
        } else if (a == L"--usbmux-port") g.opt.usbmuxPort = static_cast<uint16_t>(_wtoi(next().c_str()));
        else if (a == L"--device-port") g.opt.devicePort = static_cast<uint16_t>(_wtoi(next().c_str()));
        else if (a == L"--feedback") {
            const std::wstring v = next();
            if (v == L"default") g.opt.feedback = PenInjector::Feedback::Default;
            else if (v == L"none") g.opt.feedback = PenInjector::Feedback::None;
            else g.opt.feedback = PenInjector::Feedback::Indirect;
        } else if (a == L"--invert-tilt-x") g.opt.invertTiltX = true;
        else if (a == L"--invert-tilt-y") g.opt.invertTiltY = true;
        else if (a == L"--exit-after") g.exitAfterSec = _wtoi(next().c_str());
        else if (a == L"--video-selftest") g.selfTestFrames = _wtoi(next().c_str());
        else if (a == L"--test-pattern") ScreenCapture::useTestPattern = true;
        else if (a == L"--vdd-modes") g.vddModes = next();
        else if (a == L"--vdd-check") g.vddCheck = true;
        else if (a == L"--insecure-tcp") g.opt.insecureTcp = true;
        else if (a == L"--mdns-test-port") g.opt.mdnsTestPort = static_cast<uint16_t>(_wtoi(next().c_str()));
        else if (a == L"--forget-pairing") g.forgetPairing = true;
        else if (a == L"--pair-test-answer") {  // только для проверок: ответ на окно с кодом без окна
            const std::wstring v = next();
            g.opt.pairTestAnswer = v == L"yes" ? 1 : (v == L"no" ? 2 : 0);
        }
    }
    LocalFree(argv);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int) {
    parseArgs();
    if (!g.vddModes.empty()) {
        // Служебный запуск с правами администратора: записать разрешения iPad в драйвер и выйти.
        // Журнал не открываем, чтобы не затереть журнал основной копии ComboPad.
        std::string err;
        return VirtualDisplay::writeCustomModes(g.vddModes, err) ? 0 : 2;
    }
    if (g.forgetPairing) {
        crypto::forgetPairing();
        return 0;
    }
    if (g.opt.console && !AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    logx::init(g.opt.console);
    LOG("ComboPad %s запущен%s", kVersion, g.opt.dryRun ? " (пробный режим)" : "");

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool mediaOk = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    if (!mediaOk) LOG("Media Foundation недоступен — режим «Зеркало» работать не будет");

    if (g.vddCheck) {
        LOG("Драйвер второго монитора: %s", VirtualDisplay::driverStatusText().c_str());
        for (const MonitorInfo& m : enumMonitors()) {
            LOG("Монитор %s:", logx::toUtf8(m.label).c_str());
            LOG("  %s", VirtualDisplay::describeModePick(m.device, 2752, 2064, 60).c_str());
            LOG("  %s", VirtualDisplay::describeModePick(m.device, 2064, 2752, 60).c_str());
            const int w = m.rc.right - m.rc.left, h = m.rc.bottom - m.rc.top;
            LOG("  %s", VirtualDisplay::describeModePick(m.device, w, h, 60).c_str());
            LOG("  %s", VirtualDisplay::describeModePick(m.device, h, w, 60).c_str());
        }
        return 0;
    }

    if (g.selfTestFrames > 0) {
        g.targetSetting = loadSetting(L"TargetMonitor");
        applyTarget();
        const std::string report =
            runVideoSelfTest(g.session.videoTarget(), 0, 0, g.selfTestFrames, selfTestFile());
        LOG("Проверка видео:\n%s\nФайл: %s", report.c_str(), logx::toUtf8(selfTestFile()).c_str());
        if (mediaOk) MFShutdown();
        return 0;
    }

    HANDLE single = CreateMutexW(nullptr, TRUE, L"Local\\ComboPad.PC.SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        MessageBoxW(nullptr, L"ComboPad уже запущен — его значок в области уведомлений (у часов).", kAppName,
                    MB_OK | MB_ICONINFORMATION);
        return 0;
    }
    if (!net::startup()) {
        MessageBoxW(nullptr, L"Не удалось инициализировать сеть Windows.", kAppName, MB_OK | MB_ICONERROR);
        return 1;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = instance;
    wc.lpszClassName = L"ComboPadTrayWindow";
    RegisterClassExW(&wc);
    g.wnd = CreateWindowExW(0, wc.lpszClassName, kAppName, WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance,
                            nullptr);
    g.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    const int iconSize = GetSystemMetrics(SM_CXSMICON);
    g.icons[IconWaiting] = makeTrayIcon(RGB(0xF5, 0x9E, 0x0B), iconSize);
    g.icons[IconConnected] = makeTrayIcon(RGB(0x22, 0xC5, 0x5E), iconSize);
    g.icons[IconProblem] = makeTrayIcon(RGB(0x8E, 0x8E, 0x93), iconSize);

    g.targetSetting = loadSetting(L"TargetMonitor");
    applyTarget();
    updateTray(true);
    g.session.setWifiAuto(loadSetting(L"WiFi") != L"0");
    g.session.start(g.opt, g.wnd, WM_LINK);
    if (g.exitAfterSec > 0) SetTimer(g.wnd, kExitTimer, static_cast<UINT>(g.exitAfterSec) * 1000, nullptr);

    // Первый запуск: где искать значок и предложение запускаться вместе с Windows.
    if (loadSetting(L"Welcomed").empty() && !g.opt.dryRun && g.exitAfterSec == 0) {
        saveSetting(L"Welcomed", L"1");
        const int answer = MessageBoxW(
            g.wnd,
            L"ComboPad работает в области уведомлений — значок с пером у часов "
            L"(если его не видно, нажмите стрелку «^» рядом с часами).\n\n"
            L"Дальше откройте ComboPad на iPad и подключите его одним из способов:\n"
            L"• кабелем — нужен iTunes на ПК, задержка меньше;\n"
            L"• по Wi-Fi — на iPad «Подключить ПК по Wi-Fi», затем сравните код на iPad и на ПК.\n"
            L"Для режима «Монитор» нужен ещё драйвер Parsec VDD (меню значка → «Драйвер второго монитора…»).\n\n"
            L"Запускать ComboPad вместе с Windows?",
            kAppName, MB_YESNO | MB_ICONINFORMATION);
        if (answer == IDYES) setAutostart(true);
    }

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    g.session.stop();
    if (mediaOk) MFShutdown();
    WSACleanup();
    for (HICON i : g.icons)
        if (i) DestroyIcon(i);
    LOG("ComboPad завершён");
    if (single) CloseHandle(single);
    return 0;
}
