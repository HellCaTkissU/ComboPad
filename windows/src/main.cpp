// ComboPad для Windows: окно программы, значок в области уведомлений, связь с iPad и виртуальное перо.
//
// Окно программы — страница windows/ui/app.html (в ресурсах exe) на движке WebView2.
// Закрытое окно не выключает программу: она работает у часов, пока не нажать «Выйти».
//
// Параметры командной строки (для проверки и запасных вариантов):
//   --minimized              не показывать окно при запуске (так запускает автозапуск)
//   --console                консоль с журналом
//   --dry-run                ничего не вводить в Windows, только писать в журнал
//   --tcp HOST[:PORT]        подключаться к iPad по сети (Wi-Fi), а не по кабелю
//   --usbmux-port N          порт службы Apple Mobile Device (по умолчанию 27015)
//   --device-port N          порт приложения на iPad (по умолчанию 47800)
//   --feedback default|indirect|none   визуальный отклик Windows на перо
//   --invert-tilt-x / --invert-tilt-y  если наклон кисти работает «зеркально»
//   --exit-after N           выйти через N секунд (для автоматических проверок)
//   --video-selftest N       проверить захват и кодирование видео на N кадрах и выйти
//   --ui-shot FILE.png [--ui-page home|pen|link|display|app]   снимок окна программы и выход
//   --lang ru|en             язык надписей на этот запуск (настройка не меняется)

#include <winsock2.h>
#include <windows.h>
#include <dwmapi.h>
#include <mfapi.h>
#include <shellapi.h>

#include <algorithm>
#include <atomic>
#include <functional>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "capture.h"
#include "crypto.h"
#include "json.h"
#include "lang.h"
#include "log.h"
#include "monitors.h"
#include "net.h"
#include "resource.h"
#include "session.h"
#include "tray_icon.h"
#include "updater.h"
#include "vdisplay.h"
#include "version.h"
#include "video.h"
#include "webview.h"

namespace {

constexpr wchar_t kAppName[] = L"ComboPad";
constexpr char kVersion[] = COMBOPAD_VERSION;
constexpr UINT WM_TRAY = WM_APP + 1;
constexpr UINT WM_LINK = WM_APP + 2;
constexpr UINT WM_UI_CALL = WM_APP + 3;  // выполнить функцию в потоке окон (lParam — std::function*)
constexpr UINT kTrayId = 1;
constexpr UINT_PTR kExitTimer = 1;
constexpr UINT_PTR kTickTimer = 2;    // окно открыто: обновлять цифры раз в секунду
constexpr UINT_PTR kUpdateTimer = 3;  // проверка обновлений
constexpr UINT_PTR kShotTimer = 4;    // --ui-shot
constexpr UINT kUpdateEveryMs = 6 * 3600 * 1000;
constexpr wchar_t kRegKey[] = L"Software\\ComboPad";
constexpr wchar_t kTrayClass[] = L"ComboPadTrayWindow";
constexpr wchar_t kMainClass[] = L"ComboPadMainWindow";

enum : UINT {
    IDM_EXIT = 100,
    IDM_OPEN,
    IDM_OPENLOG,
    IDM_ABOUT,
    IDM_VIDEOTEST,
    IDM_VDDDRIVER,
    IDM_WIFI_AUTO,
    IDM_WIFI_FORGET,
    IDM_AUTOSTART,
    IDM_LANG_SYSTEM,
    IDM_LANG_RU,
    IDM_LANG_EN,
    IDM_ALLMON = 199,
    IDM_MON_BASE = 200,
    IDM_MON_LAST = 299
};
enum IconIndex { IconWaiting = 0, IconConnected = 1, IconProblem = 2 };

struct UpdateState {
    bool checking = false;
    bool checked = false;
    bool available = false;
    std::string error;
    std::string busy;  // идёт загрузка или установка — текст для окна
    updater::Release release;
};

struct App {
    Options opt;
    Session session;
    HWND wnd = nullptr;  // скрытое окно значка у часов
    UINT taskbarCreated = 0;
    UINT showMsg = 0;  // «ComboPad.Show» — вторая копия просит показать окно
    UINT quitMsg = 0;  // «ComboPadQuit» — установщик просит выйти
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
    bool startMinimized = false;
    bool wantWindow = false;  // окно попросили показать (ошибку WebView2 тогда объяснить)

    // Окно программы.
    HWND ui = nullptr;
    WebView web;
    bool webBroken = false;  // WebView2 недоступен — остаётся меню у часов
    bool pageReady = false;  // страница прислала «ready»
    std::string pendingPair; // окно с кодом, которое нужно показать (JSON)
    std::wstring pendingPairText;  // то же для обычного окна Windows, если окно программы не откроется
    std::wstring dataDir;
    std::wstring theme = L"system";
    bool hideHintShown = false;
    std::wstring uiShot;  // --ui-shot
    std::string uiPage;   // --ui-page
    std::string langArg;  // --lang

    // Скорости для окна.
    ULONGLONG rateAt = 0;
    uint64_t lastPen = 0, lastFrames = 0, lastBytes = 0;
    double penRate = 0, fpsRate = 0, kbpsRate = 0;

    // Редко меняющееся: драйвер второго монитора и служба Apple.
    ULONGLONG probesAt = 0;
    std::string vddCode, vddText, apple;

    UpdateState upd;
    bool autoUpdate = true;
};
App g;

std::string u8(const std::wstring& w) { return logx::toUtf8(w); }

// Первая буква — заглавная (и для русских букв, независимо от языка C-библиотеки).
std::wstring capitalized(std::wstring s) {
    if (!s.empty()) CharUpperBuffW(&s[0], 1);
    return s;
}

// Выйти из программы. Из колбэков WebView2 — только так, не изнутри них.
void quitSoon() {
    if (g.wnd) PostMessageW(g.wnd, WM_CLOSE, 0, 0);
}

// Выполнить fn в потоке окон (из любого потока).
void runOnUi(std::function<void()> fn) {
    auto* p = new std::function<void()>(std::move(fn));
    if (!g.wnd || !PostMessageW(g.wnd, WM_UI_CALL, 0, reinterpret_cast<LPARAM>(p))) delete p;
}

// ---------------------------------------------------------------- настройки и автозапуск

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";

std::wstring exePath() {
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(nullptr, path, MAX_PATH * 2);
    return path;
}

std::wstring autostartValue() {
    wchar_t buf[MAX_PATH * 2 + 64] = {};
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, L"ComboPad", RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    return buf;
}

bool autostartEnabled() {
    std::wstring v = autostartValue();
    if (!v.empty() && v.front() == L'"') v = v.substr(1, v.find(L'"', 1) - 1);
    return !v.empty() && _wcsicmp(v.c_str(), exePath().c_str()) == 0;
}

void setAutostart(bool on) {
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        // --minimized: при входе в Windows окно не открывается, ComboPad сразу у часов.
        const std::wstring cmd = L"\"" + exePath() + L"\" --minimized";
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
    LOG("Перо управляет: %s, область (%ld,%ld)-(%ld,%ld)", u8(label).c_str(), rc.left, rc.top, rc.right, rc.bottom);
}

std::wstring stateText(LinkState s) {
    switch (s) {
        case LinkState::Starting: return tr(L"запуск…", L"starting…");
        case LinkState::NoService:
            return tr(L"нет службы Apple Mobile Device (iTunes) — для кабеля установите iTunes, "
                      L"или подключите iPad по Wi-Fi кодом",
                      L"no Apple Mobile Device service (iTunes) — install iTunes for the cable, "
                      L"or pair the iPad over Wi-Fi with a code");
        case LinkState::NoDevice:
            return tr(L"iPad не найден. Подключите кабель и нажмите «Доверять» на iPad",
                      L"iPad not found. Connect the cable and tap “Trust” on the iPad");
        case LinkState::AppNotRunning:
            return g.opt.tcpHost.empty()
                       ? tr(L"откройте ComboPad на iPad", L"open ComboPad on the iPad")
                       : tr(L"нет связи по сети. Откройте ComboPad на iPad и включите в нём Wi-Fi",
                            L"no network connection. Open ComboPad on the iPad and turn on Wi-Fi in it");
        case LinkState::NotFound:
            return tr(L"iPad не найден: подключите кабель или откройте ComboPad на iPad в той же сети Wi-Fi",
                      L"iPad not found: connect the cable or open ComboPad on the iPad on the same Wi-Fi network");
        case LinkState::Pairing:
            return tr(L"привязка iPad по Wi-Fi: сравните код на ПК и на iPad",
                      L"pairing the iPad over Wi-Fi: compare the code on the PC and on the iPad");
        case LinkState::Connecting: return tr(L"подключение…", L"connecting…");
        case LinkState::Connected:
            return (g.session.viaWifi() ? tr(L"подключено по Wi-Fi: ", L"connected over Wi-Fi: ")
                                        : tr(L"подключено: ", L"connected: ")) +
                   g.session.peerName();
    }
    return L"";
}

std::wstring targetShown() {
    if (g.session.virtualDisplayActive()) return tr(L"iPad — второй монитор", L"iPad — second monitor");
    if (g.targetSetting == L"*") return tr(L"Все мониторы", L"All monitors");
    for (const MonitorInfo& m : g.monitors)
        if (m.device == g.effectiveDevice) return m.shown();
    return tr(L"Экран", L"Screen");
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

// ---------------------------------------------------------------- проверки для окна

std::string appleServiceState() {
    std::string r = "missing";
    if (SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT)) {
        if (SC_HANDLE svc = OpenServiceW(scm, L"Apple Mobile Device Service", SERVICE_QUERY_STATUS)) {
            SERVICE_STATUS st{};
            r = QueryServiceStatus(svc, &st) && st.dwCurrentState == SERVICE_RUNNING ? "running" : "stopped";
            CloseServiceHandle(svc);
        }
        CloseServiceHandle(scm);
    }
    if (r != "running") {
        // Служба из «Устройств Apple» (Microsoft Store) называется иначе — главное, что порт отвечает.
        std::string err;
        SOCKET s = net::connectTcp("127.0.0.1", g.opt.usbmuxPort, 300, err);
        if (s != INVALID_SOCKET) {
            net::closeSocket(s);
            r = "running";
        }
    }
    return r;
}

void refreshProbes(bool force) {
    const ULONGLONG now = GetTickCount64();
    if (!force && now < g.probesAt) return;
    g.probesAt = now + 10000;
    g.vddCode = VirtualDisplay::driverStatusCode();
    g.vddText = VirtualDisplay::driverStatusText();
    g.apple = appleServiceState();
}

bool systemDark() {
    DWORD v = 1, size = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &v, &size) != ERROR_SUCCESS)
        return false;
    return v == 0;
}

bool darkTheme() {
    if (g.theme == L"dark") return true;
    if (g.theme == L"light") return false;
    return systemDark();
}

// ---------------------------------------------------------------- состояние для окна

const char* linkCode(LinkState s) {
    switch (s) {
        case LinkState::Starting: return "starting";
        case LinkState::NoService: return "noService";
        case LinkState::Pairing: return "pairing";
        case LinkState::Connecting: return "connecting";
        case LinkState::Connected: return "connected";
        default: return "waiting";
    }
}

std::string buildState() {
    const ULONGLONG now = GetTickCount64();
    const LinkState st = g.session.state();
    const LinkStats ls = g.session.stats();
    const bool connected = st == LinkState::Connected;

    // скорости: разница с прошлым разом
    if (g.rateAt && now - g.rateAt >= 900) {
        const double dt = static_cast<double>(now - g.rateAt) / 1000.0;
        g.penRate = ls.penEvents >= g.lastPen ? static_cast<double>(ls.penEvents - g.lastPen) / dt : 0;
        g.fpsRate = ls.video.frames >= g.lastFrames ? static_cast<double>(ls.video.frames - g.lastFrames) / dt : 0;
        g.kbpsRate = ls.video.bytes >= g.lastBytes ? static_cast<double>(ls.video.bytes - g.lastBytes) * 8 / 1000 / dt
                                                   : 0;
    }
    if (!g.rateAt || now - g.rateAt >= 900) {
        g.rateAt = now;
        g.lastPen = ls.penEvents;
        g.lastFrames = ls.video.frames;
        g.lastBytes = ls.video.bytes;
    }
    refreshProbes(false);

    const std::wstring text = capitalized(stateText(st));

    const VirtualDisplay::Snapshot vd = g.session.virtualDisplay();
    const char* vdState = vd.state == VirtualDisplay::State::Ready      ? "ready"
                          : vd.state == VirtualDisplay::State::Starting ? "starting"
                          : vd.state == VirtualDisplay::State::Error    ? "error"
                                                                        : "off";
    std::wstring vdText = g.session.virtualDisplayText();

    json::Arr mons;
    for (const MonitorInfo& m : g.monitors) {
        mons.raw(json::Obj()
                     .str("device", u8(m.device))
                     .str("name", u8(m.name))
                     .num("x", static_cast<int64_t>(m.rc.left))
                     .num("y", static_cast<int64_t>(m.rc.top))
                     .num("w", static_cast<int64_t>(m.rc.right - m.rc.left))
                     .num("h", static_cast<int64_t>(m.rc.bottom - m.rc.top))
                     .boolean("primary", m.primary)
                     .boolean("ipad", vd.state == VirtualDisplay::State::Ready && vd.device == m.device)
                     .done());
    }
    const bool override = g.session.virtualDisplayActive();

    crypto::Pairing pair;
    const bool paired = crypto::loadPairing(pair);

    const bool videoOn = connected && ls.videoWanted && ls.video.width > 0;
    const char* mode = !connected ? "" : ls.displayWanted ? "monitor" : ls.videoWanted ? "mirror" : "tablet";

    json::Obj upd;
    upd.boolean("checking", g.upd.checking)
        .boolean("checked", g.upd.checked)
        .boolean("available", g.upd.available)
        .str("version", g.upd.release.version)
        .str("error", g.upd.error)
        .str("busy", g.upd.busy);

    return json::Obj()
        .str("type", "state")
        .str("version", kVersion)
        .str("link", linkCode(st))
        .str("statusText", u8(text))
        .str("peer", u8(ls.peer))
        .str("via", connected ? (ls.wifi ? "wifi" : "cable") : "")
        .num("since", connected && ls.connectedAt ? static_cast<int64_t>((now - ls.connectedAt) / 1000) : int64_t{0})
        .str("mode", mode)
        .raw("video", json::Obj()
                          .boolean("on", videoOn)
                          .num("w", ls.video.width)
                          .num("h", ls.video.height)
                          .num("outFps", static_cast<int64_t>(g.fpsRate + 0.5))
                          .num("outKbps", static_cast<int64_t>(g.kbpsRate + 0.5))
                          .str("encoder", ls.video.encoder)
                          .done())
        .raw("vdisp", json::Obj()
                          .str("state", vdState)
                          .str("text", u8(vdText))
                          .num("w", static_cast<int64_t>(vd.rect.right - vd.rect.left))
                          .num("h", static_cast<int64_t>(vd.rect.bottom - vd.rect.top))
                          .done())
        .raw("pen", json::Obj()
                        .num("events", static_cast<int64_t>(ls.penEvents))
                        .num("perSec", static_cast<int64_t>(g.penRate + 0.5))
                        .done())
        .str("app", connected ? ls.app : "")
        .raw("monitors", mons.done())
        .str("target", u8(g.targetSetting))
        .str("effective", u8(override ? vd.device : g.effectiveDevice))
        .raw("wifi", json::Obj()
                         .boolean("auto", g.session.wifiAuto())
                         .boolean("paired", paired)
                         .str("ip", pair.lastIp)
                         .done())
        .boolean("autostart", autostartEnabled())
        .str("apple", g.apple)
        .raw("vdd", json::Obj().str("code", g.vddCode).str("text", g.vddText).done())
        .str("theme", u8(g.theme))
        .str("lang", lang::code())
        .str("langSetting", lang::settingCode())
        .raw("update", upd.done())
        .boolean("autoUpdate", g.autoUpdate)
        .str("log", u8(logx::path()))
        .done();
}

void postToPage(const std::string& jsonText) {
    if (g.ui && g.pageReady) g.web.post(jsonText);
}

void pushState() {
    if (g.ui && g.pageReady) g.web.post(buildState());
}

void toast(const std::string& text) { postToPage(json::Obj().str("type", "toast").str("text", text).done()); }

// ---------------------------------------------------------------- окно программы

std::wstring loadPageHtml() {
    std::string utf8;
    // Для разработки: страница из файла, без пересборки exe.
    wchar_t dev[MAX_PATH * 2] = {};
    if (GetEnvironmentVariableW(L"COMBOPAD_UI_HTML", dev, MAX_PATH * 2)) {
        HANDLE f = CreateFileW(dev, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            const DWORD size = GetFileSize(f, nullptr);
            utf8.resize(size);
            DWORD got = 0;
            if (!ReadFile(f, utf8.data(), size, &got, nullptr)) utf8.clear();
            CloseHandle(f);
        }
    }
    if (utf8.empty()) {
        HRSRC res = FindResourceW(nullptr, MAKEINTRESOURCEW(IDR_UI_HTML), MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
        HGLOBAL h = res ? LoadResource(nullptr, res) : nullptr;
        const char* data = h ? static_cast<const char*>(LockResource(h)) : nullptr;
        if (data) utf8.assign(data, SizeofResource(nullptr, res));
    }
    if (lang::english()) {
        const std::string ru = "<html lang=\"ru\"";
        const size_t at = utf8.find(ru);
        if (at != std::string::npos) utf8.replace(at, ru.size(), "<html lang=\"en\"");
    }
    return logx::fromUtf8(utf8);
}

void applyWindowTheme() {
    if (!g.ui) return;
    const BOOL dark = darkTheme() ? TRUE : FALSE;
    DwmSetWindowAttribute(g.ui, 20 /*DWMWA_USE_IMMERSIVE_DARK_MODE*/, &dark, sizeof dark);
    // Windows 11: заголовок окна в цвет боковой панели (на Windows 10 просто не сработает).
    const COLORREF caption = dark ? RGB(0x0D, 0x13, 0x26) : RGB(0xEA, 0xEE, 0xF6);
    const COLORREF text = dark ? RGB(0xE6, 0xEB, 0xF5) : RGB(0x0F, 0x17, 0x2A);
    const COLORREF border = dark ? RGB(0x1D, 0x29, 0x45) : RGB(0xD3, 0xDA, 0xE8);
    DwmSetWindowAttribute(g.ui, 35 /*DWMWA_CAPTION_COLOR*/, &caption, sizeof caption);
    DwmSetWindowAttribute(g.ui, 36 /*DWMWA_TEXT_COLOR*/, &text, sizeof text);
    DwmSetWindowAttribute(g.ui, 34 /*DWMWA_BORDER_COLOR*/, &border, sizeof border);
    g.web.setDark(dark != FALSE);
}

void g_pairUsable(bool on);
void onWebMessage(const std::string& text);
void onWebFailed(const std::string& why);
LRESULT CALLBACK uiProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

bool createMainWindow() {
    if (g.ui) return true;
    if (g.webBroken) return false;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    static bool registered = false;
    if (!registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof wc;
        wc.lpfnWndProc = uiProc;
        wc.hInstance = inst;
        wc.hIcon = LoadIconW(inst, MAKEINTRESOURCEW(IDI_APP));
        wc.hIconSm = static_cast<HICON>(LoadImageW(inst, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                                                   GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(darkTheme() ? RGB(0x0A, 0x0F, 0x1E) : RGB(0xF3, 0xF5, 0xFA));
        wc.lpszClassName = kMainClass;
        RegisterClassExW(&wc);
        registered = true;
    }
    const std::wstring html = loadPageHtml();
    if (html.empty()) {
        onWebFailed(tr("в программе нет страницы окна", "the program has no window page"));
        return false;
    }

    // 1080×720 (в пикселях при 100 %) по центру основного монитора, не больше рабочей области.
    const UINT dpi = GetDpiForSystem();
    RECT wa{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    const int maxW = wa.right - wa.left - 40, maxH = wa.bottom - wa.top - 40;
    const int w = std::min(MulDiv(1080, static_cast<int>(dpi), 96), maxW);
    const int h = std::min(MulDiv(720, static_cast<int>(dpi), 96), maxH);
    g.ui = CreateWindowExW(0, kMainClass, kAppName, WS_OVERLAPPEDWINDOW, wa.left + (wa.right - wa.left - w) / 2,
                           wa.top + (wa.bottom - wa.top - h) / 2, w, h, nullptr, nullptr, inst, nullptr);
    if (!g.ui) {
        onWebFailed(tr("не удалось создать окно", "could not create the window"));
        return false;
    }
    applyWindowTheme();
    g.pageReady = false;
    g_pairUsable(true);  // код привязки покажем в окне, как только загрузится страница
    g.web.create(g.ui, g.dataDir, html, darkTheme(), onWebMessage, [](bool ok, const std::string& err) {
        if (!ok) {
            onWebFailed(err);
            return;
        }
        LOG("Окно: страница загружена (WebView2 %s)", u8(WebView::runtimeVersion(g.dataDir)).c_str());
        if (g.ui && !IsWindowVisible(g.ui)) g.web.setVisible(false);  // окно пока скрыто
    });
    return g.ui != nullptr;
}

void showMainWindow() {
    g.wantWindow = true;
    if (!createMainWindow()) return;
    // Развёрнутое на весь экран окно остаётся таким и после перезапуска ComboPad.
    int show = SW_SHOW;
    if (IsIconic(g.ui)) show = SW_RESTORE;
    else if (!IsWindowVisible(g.ui) && !IsZoomed(g.ui) && loadSetting(L"WindowMaximized") == L"1")
        show = SW_SHOWMAXIMIZED;
    ShowWindow(g.ui, show);
    g.web.setVisible(true);
    SetForegroundWindow(g.ui);
    if (GetForegroundWindow() != g.ui) {
        // Windows не даёт фоновой программе забрать фокус — хотя бы поверх остальных окон.
        SetWindowPos(g.ui, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        SetWindowPos(g.ui, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
        FLASHWINFO fi{sizeof fi, g.ui, FLASHW_TRAY | FLASHW_TIMERNOFG, 3, 0};
        FlashWindowEx(&fi);
    }
    g.monitors = enumMonitors();
    refreshProbes(true);
    pushState();
    SetTimer(g.ui, kTickTimer, 1000, nullptr);
}

// Ответ на код привязки, если окно закрыли, не ответив.
void declinePendingPair();

void hideMainWindow() {
    if (!g.ui || !IsWindowVisible(g.ui)) return;
    declinePendingPair();
    g.wantWindow = false;
    saveSetting(L"WindowMaximized", IsZoomed(g.ui) ? L"1" : L"0");
    ShowWindow(g.ui, SW_HIDE);
    g.web.setVisible(false);
    KillTimer(g.ui, kTickTimer);
    if (!g.hideHintShown) {
        g.hideHintShown = true;
        saveSetting(L"HideHint", L"1");
        balloon(tr(L"ComboPad работает дальше", L"ComboPad keeps running"),
                tr(L"Окно закрыто, но перо и связь с iPad работают. Открыть окно — значок ComboPad у часов.",
                   L"The window is closed, but the pen and the iPad connection keep working. "
                   L"To open the window, click the ComboPad icon next to the clock."));
    }
}

// ---------------------------------------------------------------- привязка по коду в окне

class UiPairPrompt final : public PairPrompt {
public:
    bool show(const std::wstring& ipadName, const std::wstring& code, bool replacesOther, int seconds) override {
        if (!usable.load()) return false;  // окна нет — спросит обычное окно Windows
        answer_ = 0;
        std::wstring text =
            lang::english()
                ? L"iPad “" + ipadName + L"” wants to connect to this computer over Wi-Fi.\n\nCode:   " + code +
                      L"\n\nDoes the iPad show the same code right now? Click “Yes” only if the codes match."
                : L"iPad «" + ipadName + L"» хочет подключиться к этому компьютеру по Wi-Fi.\n\nКод:   " + code +
                      L"\n\nНа экране iPad сейчас такой же код? Нажмите «Да», только если коды совпадают.";
        const std::string msg = json::Obj()
                                    .str("type", "pair")
                                    .str("code", u8(code))
                                    .str("name", u8(ipadName))
                                    .boolean("replaces", replacesOther)
                                    .num("seconds", seconds)
                                    .done();
        runOnUi([msg, text] {
            g.pendingPair = msg;
            g.pendingPairText = text;
            showMainWindow();
            postToPage(msg);
        });
        return true;
    }
    int answer() override { return answer_.load(); }
    void close() override {
        runOnUi([] {
            if (g.pendingPair.empty()) return;
            g.pendingPair.clear();
            postToPage(json::Obj().str("type", "pairClose").done());
        });
    }
    void setAnswer(int a) {
        int none = 0;
        answer_.compare_exchange_strong(none, a);
    }

    std::atomic<bool> usable{false};  // страница окна готова

private:
    std::atomic<int> answer_{0};
};
UiPairPrompt g_pair;

void g_pairUsable(bool on) { g_pair.usable = on; }

void declinePendingPair() {
    if (g.pendingPair.empty()) return;
    g_pair.setAnswer(IDNO);
    g.pendingPair.clear();
}

void onWebFailed(const std::string& why) {
    LOG("Окно: не открылось — %s. Остаётся меню значка у часов.", why.c_str());
    const bool wasVisible = g.ui && IsWindowVisible(g.ui);
    g.webBroken = true;
    g.pageReady = false;
    g_pair.usable = false;
    if (!g.pendingPair.empty()) {
        // Код уже ждёт ответа — спросить обычным окном Windows.
        const std::wstring text = g.pendingPairText;
        g.pendingPair.clear();
        std::thread([text] {
            const int r = MessageBoxW(nullptr, text.c_str(), tr(L"ComboPad — новый iPad", L"ComboPad — new iPad"),
                                      MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_TOPMOST | MB_SETFOREGROUND);
            g_pair.setAnswer(r == IDYES ? IDYES : IDNO);
        }).detach();
    }
    if (g.ui) {
        HWND w = g.ui;
        g.ui = nullptr;
        DestroyWindow(w);
    }
    runOnUi([] { g.web.destroy(); });  // не изнутри колбэка WebView2
    if (wasVisible || g.wantWindow) {
        g.wantWindow = false;
        const std::wstring text =
            lang::english()
                ? L"The ComboPad window did not open: " + logx::fromUtf8(why) +
                      L".\n\nComboPad is still running — its menu is next to the clock (the pen icon).\n"
                      L"The window needs Microsoft Edge WebView2 Runtime. Open the download page?"
                : L"Окно ComboPad не открылось: " + logx::fromUtf8(why) +
                      L".\n\nComboPad при этом работает — его меню у часов (значок с пером).\n"
                      L"Окну нужен компонент Microsoft Edge WebView2 Runtime. Открыть страницу загрузки?";
        if (MessageBoxW(nullptr, text.c_str(), kAppName, MB_YESNO | MB_ICONWARNING) == IDYES)
            ShellExecuteW(nullptr, L"open", L"https://developer.microsoft.com/microsoft-edge/webview2/", nullptr,
                          nullptr, SW_SHOWNORMAL);
    }
}

// ---------------------------------------------------------------- обновления

void scheduleUpdateCheck(UINT ms) {
    if (g.autoUpdate) SetTimer(g.wnd, kUpdateTimer, ms, nullptr);
    else KillTimer(g.wnd, kUpdateTimer);
}

void startUpdateCheck(bool manual) {
    if (g.upd.checking || !g.upd.busy.empty()) return;
    g.upd.checking = true;
    g.upd.error.clear();
    pushState();
    std::thread([manual] {
        updater::Release r;
        std::string err;
        const bool ok = updater::latest(r, err);
        runOnUi([ok, r, err, manual] {
            g.upd.checking = false;
            g.upd.checked = ok;
            if (!ok) {
                g.upd.error = err;
                LOG("Обновления: не удалось проверить — %s", err.c_str());
            } else {
                const bool was = g.upd.available;
                g.upd.release = r;
                g.upd.error.clear();
                g.upd.available = updater::compareVersions(r.version, kVersion) > 0 && !r.setupUrl.empty();
                LOG("Обновления: последняя версия %s%s", r.version.c_str(),
                    g.upd.available ? " — можно обновить" : "");
                if (g.upd.available && !was && !manual)
                    balloon(tr(L"Доступна ComboPad ", L"ComboPad available: ") + logx::fromUtf8(r.version),
                            tr(L"Откройте окно ComboPad, чтобы обновить. Настройки сохранятся.",
                               L"Open the ComboPad window to update. Your settings will be kept."));
            }
            pushState();
        });
    }).detach();
}

void startUpdateInstall() {
    if (!g.upd.available || !g.upd.busy.empty()) return;
    g.upd.busy = tr("Скачиваю обновление…", "Downloading the update…");
    g.upd.error.clear();
    pushState();
    const updater::Release rel = g.upd.release;
    std::thread([rel] {
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        const std::wstring dir = std::wstring(tmp) + L"ComboPad-update";
        CreateDirectoryW(dir.c_str(), nullptr);
        const std::wstring path = dir + L"\\ComboPad-Setup-" + logx::fromUtf8(rel.version) + L".exe";
        std::string err;
        const bool ok = updater::downloadSetup(rel, path, [](int pct) {
            runOnUi([pct] {
                g.upd.busy = pct >= 0 ? tr("Скачиваю… ", "Downloading… ") + std::to_string(pct) + " %"
                                : std::string(tr("Скачиваю…", "Downloading…"));
                pushState();
            });
        }, err);
        runOnUi([ok, err, path, dir] {
            if (!ok) {
                g.upd.busy.clear();
                g.upd.error = err;
                LOG("Обновление: %s", err.c_str());
                toast(tr("Не удалось обновить: ", "Update failed: ") + err);
                pushState();
                return;
            }
            g.upd.busy = tr("Устанавливаю…", "Installing…");
            pushState();
            // Тихая установка: установщик закроет эту копию, заменит программу и запустит новую.
            std::wstring cmd = L"\"" + path + L"\" --yes --app-args \"\"";
            STARTUPINFOW si{};
            si.cb = sizeof si;
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, dir.c_str(), &si,
                                &pi)) {
                g.upd.busy.clear();
                g.upd.error = tr("не удалось запустить установщик", "could not start the installer");
                LOG("Обновление: не удалось запустить установщик (код %lu)", GetLastError());
                pushState();
                return;
            }
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            LOG("Обновление: запущен установщик %s", u8(path).c_str());
            quitSoon();  // выйти сразу: установщик ждёт, пока эта копия закроется
        });
    }).detach();
}

// ---------------------------------------------------------------- команды

void runVideoTest() {
    if (g.selfTestRunning.exchange(true)) return;
    const VideoTarget target = g.session.videoTarget();
    std::thread([target] {
        const std::string report = runVideoSelfTest(target, 0, 0, 120, selfTestFile());
        LOG("Проверка видео:\n%s", report.c_str());
        runOnUi([report] {
            g.selfTestRunning = false;
            if (g.ui && g.pageReady) {
                postToPage(json::Obj().str("type", "videoTest").str("report", report).done());
            } else {
                const std::wstring text = tr(L"Проверка видео (120 кадров):\n\n", L"Video check (120 frames):\n\n") + logx::fromUtf8(report);
                MessageBoxW(nullptr, text.c_str(), kAppName, MB_OK | MB_ICONINFORMATION | MB_TOPMOST);
            }
        });
    }).detach();
}

void setTargetSetting(const std::wstring& v) {
    g.targetSetting = v;
    saveSetting(L"TargetMonitor", g.targetSetting);
    applyTarget();
    pushState();
}

// Язык программы: сохранить и сразу перерисовать окно, подсказку значка и тексты проверок.
void setLanguage(lang::Setting ls) {
    lang::set(ls);
    saveSetting(L"Language", logx::fromUtf8(lang::settingCode()));
    LOG("Язык программы: %s (%s)", lang::settingCode(), lang::code());
    updateTray(false);
    refreshProbes(true);
    pushState();
}

void onWebMessage(const std::string& text) {
    json::Value m;
    if (!json::parse(text, m)) return;
    const std::string cmd = m["cmd"].str();
    if (cmd == "ready") {
        g.pageReady = true;
        g_pair.usable = true;
        pushState();
        if (!g.pendingPair.empty()) postToPage(g.pendingPair);
        if (!g.uiPage.empty()) postToPage(json::Obj().str("type", "go").str("page", g.uiPage).done());
        if (!g.uiShot.empty()) SetTimer(g.ui, kShotTimer, 3500, nullptr);
    } else if (cmd == "setTarget") {
        const std::wstring v = logx::fromUtf8(m["value"].str());
        bool valid = v.empty() || v == L"*";
        for (const MonitorInfo& x : g.monitors) valid = valid || x.device == v;
        if (valid) setTargetSetting(v);
    } else if (cmd == "setWifiAuto") {
        const bool on = m["on"].boolean();
        g.session.setWifiAuto(on);
        saveSetting(L"WiFi", on ? L"1" : L"0");
        pushState();
    } else if (cmd == "forgetPairing") {
        crypto::forgetPairing();
        LOG("Wi-Fi: привязка iPad удалена");
        toast(tr("Привязка iPad удалена", "The iPad pairing was removed"));
        pushState();
    } else if (cmd == "setAutostart") {
        const bool on = m["on"].boolean();
        setAutostart(on);
        toast(on ? tr("ComboPad будет запускаться вместе с Windows", "ComboPad will start with Windows")
                 : tr("Автозапуск выключен", "Start with Windows is off"));
        pushState();
    } else if (cmd == "videoTest") {
        runVideoTest();
    } else if (cmd == "openLog") {
        ShellExecuteW(nullptr, L"open", logx::path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (cmd == "open") {
        const std::string url = m["url"].str();
        if (url.rfind("https://", 0) == 0)
            ShellExecuteW(nullptr, L"open", logx::fromUtf8(url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (cmd == "hide") {
        hideMainWindow();
    } else if (cmd == "quit") {
        quitSoon();
    } else if (cmd == "pairAnswer") {
        const bool yes = m["yes"].boolean();
        g_pair.setAnswer(yes ? IDYES : IDNO);
        if (!yes) g.pendingPair.clear();
    } else if (cmd == "theme") {
        const std::string v = m["value"].str();
        if (v == "system" || v == "light" || v == "dark") {
            g.theme = logx::fromUtf8(v);
            saveSetting(L"Theme", g.theme);
            applyWindowTheme();
            pushState();
        }
    } else if (cmd == "lang") {
        lang::Setting ls;
        if (lang::parseSetting(m["value"].str(), ls)) setLanguage(ls);
    } else if (cmd == "checkUpdate") {
        startUpdateCheck(true);
    } else if (cmd == "installUpdate") {
        startUpdateInstall();
    } else if (cmd == "setAutoUpdate") {
        g.autoUpdate = m["on"].boolean(true);
        saveSetting(L"AutoUpdate", g.autoUpdate ? L"1" : L"0");
        scheduleUpdateCheck(5000);
        pushState();
    }
}

// ---------------------------------------------------------------- меню у часов

void onLinkChanged() {
    pushState();
    const LinkState st = g.session.state();
    if (st == g.shownState) return;
    g.shownState = st;
    updateTray(false);
    if (st == LinkState::Connected) {
        balloon(tr(L"iPad подключён", L"iPad connected"), tr(L"Перо управляет: ", L"The pen controls: ") + targetShown());
        g.wasConnected = true;
    } else if (g.wasConnected && st != LinkState::Connecting) {
        balloon(tr(L"iPad отключён", L"iPad disconnected"), capitalized(stateText(st)));
        g.wasConnected = false;
    }
}

void showAbout() {
    std::wstring text = L"ComboPad " + logx::fromUtf8(kVersion);
    if (lang::english())
        text += L"\n\niPad + Apple Pencil Pro as a drawing tablet.\n\n"
                L"1. Open ComboPad on the iPad and connect it with a cable\n"
                L"    or over Wi-Fi (on the iPad: “Connect the PC over Wi-Fi”, then the code).\n"
                L"2. In the icon menu, choose the monitor the pen controls.\n"
                L"3. Krita: Settings → Tablet → “Windows 8+ Pointer Input”.\n"
                L"    Clip Studio Paint: File → Preferences → Tablet → “TabletPC”.\n\n"
                L"Log: " + logx::path();
    else
        text += L"\n\niPad + Apple Pencil Pro как графический планшет.\n\n"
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
    } else if (cmd == IDM_OPEN) {
        showMainWindow();
    } else if (cmd == IDM_OPENLOG) {
        ShellExecuteW(nullptr, L"open", logx::path().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else if (cmd == IDM_ABOUT) {
        showAbout();
    } else if (cmd == IDM_VDDDRIVER) {
        const std::wstring status = logx::fromUtf8(VirtualDisplay::driverStatusText());
        const std::wstring text =
            lang::english()
                ? L"Parsec VDD second-monitor driver: " + status +
                      L".\n\nIt is needed for the “Monitor” mode on the iPad: Windows sees the iPad as a real "
                      L"second screen.\n"
                      L"The driver is free and signed. Recommended version: 0.41 (stable).\n"
                      L"To install: download parsec-vdd-0.41.0.0.exe and run it (administrator rights needed).\n\n"
                      L"Open the page with the description and download links?"
                : L"Драйвер второго монитора Parsec VDD: " + status +
                      L".\n\nОн нужен для режима «Монитор» на iPad: Windows видит iPad как настоящий второй экран.\n"
                      L"Драйвер бесплатный и подписан. Рекомендуемая версия — 0.41 (стабильная).\n"
                      L"Установка: скачать parsec-vdd-0.41.0.0.exe и запустить (нужны права администратора).\n\n"
                      L"Открыть страницу с описанием и ссылками на загрузку?";
        if (MessageBoxW(g.wnd, text.c_str(), kAppName, MB_YESNO | MB_ICONINFORMATION) == IDYES)
            ShellExecuteW(nullptr, L"open", L"https://github.com/nomi-san/parsec-vdd/releases/tag/v0.41", nullptr,
                          nullptr, SW_SHOWNORMAL);
    } else if (cmd == IDM_VIDEOTEST) {
        runVideoTest();
    } else if (cmd == IDM_WIFI_AUTO) {
        const bool on = !g.session.wifiAuto();
        g.session.setWifiAuto(on);
        saveSetting(L"WiFi", on ? L"1" : L"0");
        pushState();
    } else if (cmd == IDM_WIFI_FORGET) {
        if (MessageBoxW(g.wnd,
                        tr(L"Забыть iPad для Wi-Fi? По кабелю всё продолжит работать, а для Wi-Fi iPad нужно будет "
                           L"привязать заново: кабелем или кодом (на iPad: Настройки → «Подключить ПК по Wi-Fi»).",
                           L"Forget the iPad for Wi-Fi? Everything keeps working over the cable, but for Wi-Fi the "
                           L"iPad will need to be paired again: with a cable or a code (on the iPad: Settings → "
                           L"“Connect the PC over Wi-Fi”)."),
                        kAppName, MB_YESNO | MB_ICONQUESTION) == IDYES) {
            crypto::forgetPairing();
            LOG("Wi-Fi: привязка iPad удалена");
            pushState();
        }
    } else if (cmd == IDM_AUTOSTART) {
        setAutostart(!autostartEnabled());
        pushState();
    } else if (cmd == IDM_LANG_SYSTEM) {
        setLanguage(lang::Setting::System);
    } else if (cmd == IDM_LANG_RU) {
        setLanguage(lang::Setting::Ru);
    } else if (cmd == IDM_LANG_EN) {
        setLanguage(lang::Setting::En);
    } else if (cmd == IDM_ALLMON) {
        setTargetSetting(L"*");
    } else if (cmd >= IDM_MON_BASE && cmd <= IDM_MON_LAST) {
        const size_t i = cmd - IDM_MON_BASE;
        if (i < g.monitors.size()) setTargetSetting(g.monitors[i].device);
    }
}

void showMenu() {
    g.monitors = enumMonitors();
    HMENU menu = CreatePopupMenu();
    if (!g.webBroken) {
        AppendMenuW(menu, MF_STRING, IDM_OPEN, tr(L"Открыть ComboPad", L"Open ComboPad"));
        SetMenuDefaultItem(menu, IDM_OPEN, FALSE);
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    }
    const std::wstring status = capitalized(stateText(g.session.state()));
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, status.c_str());
    const std::wstring vd = g.session.virtualDisplayText();
    if (!vd.empty()) AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, vd.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    HMENU sub = CreatePopupMenu();
    for (size_t i = 0; i < g.monitors.size() && IDM_MON_BASE + i <= IDM_MON_LAST; ++i) {
        const bool checked = g.targetSetting != L"*" && g.monitors[i].device == g.effectiveDevice;
        AppendMenuW(sub, MF_STRING | (checked ? MF_CHECKED : 0u), IDM_MON_BASE + i, g.monitors[i].shown().c_str());
    }
    AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(sub, MF_STRING | (g.targetSetting == L"*" ? MF_CHECKED : 0u), IDM_ALLMON,
                tr(L"Все мониторы", L"All monitors"));
    if (g.session.virtualDisplayActive()) {
        AppendMenuW(sub, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(sub, MF_STRING | MF_GRAYED, 0,
                    tr(L"Сейчас перо работает на втором мониторе iPad", L"The pen is on the iPad second monitor now"));
    }
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(sub), tr(L"Перо управляет монитором", L"Pen monitor"));

    // Wi-Fi
    HMENU wifi = CreatePopupMenu();
    crypto::Pairing pair;
    if (crypto::loadPairing(pair)) {
        const std::wstring info =
            tr(L"iPad привязан", L"iPad paired") +
            (pair.lastIp.empty() ? std::wstring()
                                 : tr(L" (последний адрес ", L" (last address ") + logx::fromUtf8(pair.lastIp) + L")");
        AppendMenuW(wifi, MF_STRING | MF_GRAYED, 0, info.c_str());
    } else {
        AppendMenuW(wifi, MF_STRING | MF_GRAYED, 0,
                    tr(L"iPad не привязан. Привязать: кабелем или на iPad", L"iPad not paired. Pair it with a cable or on the iPad:"));
        AppendMenuW(wifi, MF_STRING | MF_GRAYED, 0,
                    tr(L"«Настройки → Подключить ПК по Wi-Fi» (код)", L"“Settings → Connect the PC over Wi-Fi” (code)"));
    }
    AppendMenuW(wifi, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(wifi, MF_STRING | (g.session.wifiAuto() ? MF_CHECKED : 0u), IDM_WIFI_AUTO,
                tr(L"Подключаться по Wi-Fi, если нет кабеля", L"Connect over Wi-Fi when there is no cable"));
    AppendMenuW(wifi, MF_STRING | (pair.valid() ? 0u : MF_GRAYED), IDM_WIFI_FORGET, tr(L"Забыть iPad…", L"Forget iPad…"));
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(wifi), L"Wi-Fi");
    AppendMenuW(menu, MF_STRING | (autostartEnabled() ? MF_CHECKED : 0u), IDM_AUTOSTART,
                tr(L"Запускать вместе с Windows", L"Start with Windows"));
    HMENU language = CreatePopupMenu();
    const lang::Setting ls = lang::setting();
    AppendMenuW(language, MF_STRING | (ls == lang::Setting::System ? MF_CHECKED : 0u), IDM_LANG_SYSTEM,
                tr(L"Как в Windows", L"Same as Windows"));
    AppendMenuW(language, MF_STRING | (ls == lang::Setting::Ru ? MF_CHECKED : 0u), IDM_LANG_RU, L"Русский");
    AppendMenuW(language, MF_STRING | (ls == lang::Setting::En ? MF_CHECKED : 0u), IDM_LANG_EN, L"English");
    AppendMenuW(menu, MF_POPUP, reinterpret_cast<UINT_PTR>(language), L"Язык · Language");

    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (g.selfTestRunning ? MF_GRAYED : 0u), IDM_VIDEOTEST,
                tr(L"Проверить видео", L"Check video"));
    AppendMenuW(menu, MF_STRING, IDM_VDDDRIVER, tr(L"Драйвер второго монитора…", L"Second monitor driver…"));
    AppendMenuW(menu, MF_STRING, IDM_OPENLOG, tr(L"Открыть журнал", L"Open log"));
    AppendMenuW(menu, MF_STRING, IDM_ABOUT, tr(L"О программе", L"About"));
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, tr(L"Выйти", L"Quit"));

    POINT pt;
    GetCursorPos(&pt);
    SetForegroundWindow(g.wnd);
    const UINT cmd = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, g.wnd, nullptr));
    PostMessageW(g.wnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd) handleCommand(cmd);
}

void openWindowOrMenu() {
    if (g.webBroken) showMenu();
    else showMainWindow();
}

// ---------------------------------------------------------------- оконные процедуры

LRESULT CALLBACK uiProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g.quitMsg && msg == g.quitMsg) {
        DestroyWindow(g.wnd);
        return 0;
    }
    switch (msg) {
        case WM_SIZE:
            g.web.resize();
            if (wp == SIZE_MINIMIZED) g.web.setVisible(false);
            else if (IsWindowVisible(hwnd)) g.web.setVisible(true);
            return 0;
        case WM_MOVE:
        case WM_MOVING:
            g.web.parentMoved();
            break;
        case WM_ACTIVATE:
            if (LOWORD(wp) != WA_INACTIVE) g.web.focus();
            break;
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            const int dpi = static_cast<int>(GetDpiForWindow(hwnd));
            mmi->ptMinTrackSize.x = MulDiv(880, dpi, 96);
            mmi->ptMinTrackSize.y = MulDiv(600, dpi, 96);
            return 0;
        }
        case WM_DPICHANGED: {
            const RECT* r = reinterpret_cast<const RECT*>(lp);
            SetWindowPos(hwnd, nullptr, r->left, r->top, r->right - r->left, r->bottom - r->top,
                         SWP_NOZORDER | SWP_NOACTIVATE);
            return 0;
        }
        case WM_SETTINGCHANGE:
            if (lp && wcscmp(reinterpret_cast<const wchar_t*>(lp), L"ImmersiveColorSet") == 0) {
                applyWindowTheme();
                pushState();
            }
            break;
        case WM_TIMER:
            if (wp == kTickTimer) {
                pushState();
            } else if (wp == kShotTimer) {
                KillTimer(hwnd, kShotTimer);
                g.web.capture(g.uiShot, [](bool ok) {
                    LOG("Окно: снимок %s%s", u8(g.uiShot).c_str(), ok ? "" : " не записан");
                    quitSoon();
                });
            }
            return 0;
        case WM_CLOSE:
            hideMainWindow();
            return 0;
        case WM_DESTROY:
            if (g.ui == hwnd) g.ui = nullptr;
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (g.taskbarCreated && msg == g.taskbarCreated) {  // Проводник перезапустился — вернуть значок
        updateTray(true);
        return 0;
    }
    if (g.showMsg && msg == g.showMsg) {  // запустили вторую копию — показать окно этой
        openWindowOrMenu();
        return 0;
    }
    if (g.quitMsg && msg == g.quitMsg) {  // установщик просит выйти
        DestroyWindow(hwnd);
        return 0;
    }
    switch (msg) {
        case WM_TRAY:
            switch (LOWORD(lp)) {
                case WM_CONTEXTMENU:
                    showMenu();
                    break;
                case NIN_SELECT:
                case NIN_KEYSELECT:
                case NIN_BALLOONUSERCLICK:
                    openWindowOrMenu();
                    break;
            }
            return 0;
        case WM_LINK:
            onLinkChanged();
            return 0;
        case WM_UI_CALL: {
            std::unique_ptr<std::function<void()>> fn(reinterpret_cast<std::function<void()>*>(lp));
            if (fn && *fn) (*fn)();
            return 0;
        }
        case WM_DISPLAYCHANGE:
            applyTarget();
            pushState();
            return 0;
        case WM_TIMER:
            if (wp == kExitTimer) {
                DestroyWindow(hwnd);
            } else if (wp == kUpdateTimer) {
                scheduleUpdateCheck(kUpdateEveryMs);
                startUpdateCheck(false);
            }
            return 0;
        case WM_DESTROY: {
            declinePendingPair();
            if (g.ui && IsWindowVisible(g.ui) && g.uiShot.empty())
                saveSetting(L"WindowMaximized", IsZoomed(g.ui) ? L"1" : L"0");
            g.web.destroy();
            if (g.ui) {
                HWND w = g.ui;
                g.ui = nullptr;
                DestroyWindow(w);
            }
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
        else if (a == L"--minimized") g.startMinimized = true;
        else if (a == L"--dry-run") g.opt.dryRun = true;
        else if (a == L"--tcp") {
            std::string v = u8(next());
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
        else if (a == L"--ui-shot") g.uiShot = next();
        else if (a == L"--ui-page") g.uiPage = u8(next());
        else if (a == L"--lang") g.langArg = u8(next());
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
    {
        lang::Setting ls = lang::Setting::System;
        lang::parseSetting(u8(loadSetting(L"Language")), ls);
        if (!g.langArg.empty()) lang::parseSetting(g.langArg, ls);  // только на этот запуск
        lang::set(ls);
    }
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

    g.showMsg = RegisterWindowMessageW(L"ComboPad.Show");
    g.quitMsg = RegisterWindowMessageW(L"ComboPadQuit");
    HANDLE single = nullptr;
    if (!g.vddCheck && g.selfTestFrames == 0) {
        // Вторая копия не трогает журнал первой: просит её показать окно и выходит.
        single = CreateMutexW(nullptr, TRUE, L"Local\\ComboPad.PC.SingleInstance");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            if (!g.startMinimized) {
                if (HWND other = FindWindowW(kTrayClass, nullptr)) {
                    DWORD pid = 0;
                    GetWindowThreadProcessId(other, &pid);
                    AllowSetForegroundWindow(pid);
                    PostMessageW(other, g.showMsg, 0, 0);
                }
            }
            if (single) CloseHandle(single);
            return 0;
        }
    }

    if (g.opt.console && !AttachConsole(ATTACH_PARENT_PROCESS)) AllocConsole();
    logx::init(g.opt.console);
    LOG("ComboPad %s запущен%s", kVersion, g.opt.dryRun ? " (пробный режим)" : "");
    {
        g.dataDir = logx::path();
        const size_t slash = g.dataDir.find_last_of(L'\\');
        if (slash != std::wstring::npos) g.dataDir.resize(slash);
    }

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool oleOk = SUCCEEDED(OleInitialize(nullptr));  // окну WebView2 нужен однопоточный COM
    const bool mediaOk = SUCCEEDED(MFStartup(MF_VERSION, MFSTARTUP_LITE));
    if (!mediaOk) LOG("Media Foundation недоступен — режим «Зеркало» работать не будет");

    if (g.vddCheck) {
        LOG("Драйвер второго монитора: %s", VirtualDisplay::driverStatusText().c_str());
        for (const MonitorInfo& m : enumMonitors()) {
            LOG("Монитор %s:", u8(m.label).c_str());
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
        LOG("Проверка видео:\n%s\nФайл: %s", report.c_str(), u8(selfTestFile()).c_str());
        if (mediaOk) MFShutdown();
        return 0;
    }

    if (!net::startup()) {
        MessageBoxW(nullptr, tr(L"Не удалось инициализировать сеть Windows.", L"Could not initialize Windows networking."),
                    kAppName, MB_OK | MB_ICONERROR);
        return 1;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof wc;
    wc.lpfnWndProc = wndProc;
    wc.hInstance = instance;
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_APP));
    wc.lpszClassName = kTrayClass;
    RegisterClassExW(&wc);
    g.wnd = CreateWindowExW(0, wc.lpszClassName, kAppName, WS_OVERLAPPED, 0, 0, 0, 0, nullptr, nullptr, instance,
                            nullptr);
    g.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");

    const int iconSize = GetSystemMetrics(SM_CXSMICON);
    g.icons[IconWaiting] = makeTrayIcon(RGB(0xF5, 0x9E, 0x0B), iconSize);
    g.icons[IconConnected] = makeTrayIcon(RGB(0x22, 0xC5, 0x5E), iconSize);
    g.icons[IconProblem] = makeTrayIcon(RGB(0x8E, 0x8E, 0x93), iconSize);

    g.theme = loadSetting(L"Theme");
    if (g.theme != L"light" && g.theme != L"dark") g.theme = L"system";
    g.autoUpdate = loadSetting(L"AutoUpdate") != L"0";
    g.hideHintShown = !loadSetting(L"HideHint").empty();

    g.targetSetting = loadSetting(L"TargetMonitor");
    applyTarget();
    updateTray(true);
    g.session.setWifiAuto(loadSetting(L"WiFi") != L"0");
    g.session.setPairPrompt(&g_pair);
    g.session.start(g.opt, g.wnd, WM_LINK);
    if (g.exitAfterSec > 0) SetTimer(g.wnd, kExitTimer, static_cast<UINT>(g.exitAfterSec) * 1000, nullptr);

    // Автозапуск прежних версий открывал бы окно при входе в Windows — добавить --minimized.
    if (autostartEnabled() && autostartValue().find(L"--minimized") == std::wstring::npos) setAutostart(true);

    const bool firstRun = loadSetting(L"Welcomed").empty();
    const bool testRun = g.exitAfterSec > 0 && g.uiShot.empty();  // автоматические проверки — без окна
    if (!g.uiShot.empty()) {
        showMainWindow();
    } else if (!testRun) {
        if (firstRun) saveSetting(L"Welcomed", L"1");
        if (g.startMinimized && !firstRun) createMainWindow();  // окно готово, но скрыто — до щелчка по значку
        else showMainWindow();
        scheduleUpdateCheck(20000);
    }

    MSG m;
    while (GetMessageW(&m, nullptr, 0, 0) > 0) {
        TranslateMessage(&m);
        DispatchMessageW(&m);
    }

    g.session.setPairPrompt(nullptr);
    g.session.stop();
    g.web.destroy();
    if (mediaOk) MFShutdown();
    WSACleanup();
    for (HICON i : g.icons)
        if (i) DestroyIcon(i);
    if (oleOk) OleUninitialize();
    LOG("ComboPad завершён");
    if (single) CloseHandle(single);
    return 0;
}
