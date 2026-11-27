#include "vdisplay.h"

#include <cfgmgr32.h>
#include <objbase.h>
#include <setupapi.h>
#include <shellapi.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwchar>
#include <cwctype>
#include <iterator>

#include "lang.h"
#include "log.h"

namespace {

// Константы драйвера Parsec VDD (по описанию проекта parsec-vdd).
const GUID kVddAdapterGuid = {0x00b41627, 0x04c4, 0x429e, {0xa2, 0x6e, 0x02, 0x65, 0xcf, 0x50, 0xc8, 0xfa}};
const GUID kDisplayClassGuid = {0x4d36e968, 0xe325, 0x11ce, {0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}};
constexpr wchar_t kVddHardwareId[] = L"Root\\Parsec\\VDA";
constexpr wchar_t kVddMonitorId[] = L"PSCCDD0";
constexpr wchar_t kVddMonitorName[] = L"ParsecVDA";
constexpr wchar_t kVddRegKey[] = L"SOFTWARE\\Parsec\\vdd";
constexpr DWORD kIoctlAdd = 0x0022e004;
constexpr DWORD kIoctlRemove = 0x0022a008;
constexpr DWORD kIoctlUpdate = 0x0022a00c;
constexpr int kMaxCustomModes = 5;

enum class DriverStatus { Ok, NotInstalled, Disabled, RestartRequired, Problem };

DriverStatus queryDriver() {
    HDEVINFO di = SetupDiGetClassDevsW(&kDisplayClassGuid, nullptr, nullptr, DIGCF_PRESENT);
    if (di == INVALID_HANDLE_VALUE) return DriverStatus::NotInstalled;
    DriverStatus result = DriverStatus::NotInstalled;
    SP_DEVINFO_DATA dd{};
    dd.cbSize = sizeof dd;
    for (DWORD i = 0; SetupDiEnumDeviceInfo(di, i, &dd); ++i) {
        wchar_t ids[2048] = {};
        DWORD type = 0;
        if (!SetupDiGetDeviceRegistryPropertyW(di, &dd, SPDRP_HARDWAREID, &type, reinterpret_cast<BYTE*>(ids),
                                               sizeof ids - 2 * sizeof(wchar_t), nullptr))
            continue;
        bool match = false;
        for (const wchar_t* p = ids; *p; p += wcslen(p) + 1)
            if (_wcsicmp(p, kVddHardwareId) == 0) match = true;
        if (!match) continue;

        ULONG status = 0, problem = 0;
        if (CM_Get_DevNode_Status(&status, &problem, dd.DevInst, 0) != CR_SUCCESS) {
            result = DriverStatus::Problem;
        } else if (status & DN_HAS_PROBLEM) {
            if (problem == CM_PROB_NEED_RESTART) result = DriverStatus::RestartRequired;
            else if (problem == CM_PROB_DISABLED || problem == CM_PROB_HARDWARE_DISABLED) result = DriverStatus::Disabled;
            else result = DriverStatus::Problem;
        } else if (status & (DN_DRIVER_LOADED | DN_STARTED)) {
            result = DriverStatus::Ok;
        } else {
            result = DriverStatus::Problem;
        }
        break;
    }
    SetupDiDestroyDeviceInfoList(di);
    return result;
}

HANDLE openVdd(DWORD& lastError) {
    lastError = ERROR_NOT_FOUND;
    HANDLE handle = INVALID_HANDLE_VALUE;
    HDEVINFO di = SetupDiGetClassDevsW(&kVddAdapterGuid, nullptr, nullptr, DIGCF_PRESENT | DIGCF_DEVICEINTERFACE);
    if (di == INVALID_HANDLE_VALUE) return handle;
    SP_DEVICE_INTERFACE_DATA idata{};
    idata.cbSize = sizeof idata;
    for (DWORD i = 0; handle == INVALID_HANDLE_VALUE && SetupDiEnumDeviceInterfaces(di, nullptr, &kVddAdapterGuid, i, &idata);
         ++i) {
        DWORD need = 0;
        SetupDiGetDeviceInterfaceDetailW(di, &idata, nullptr, 0, &need, nullptr);
        if (need == 0) continue;
        std::vector<BYTE> buf(need);
        auto* detail = reinterpret_cast<SP_DEVICE_INTERFACE_DETAIL_DATA_W*>(buf.data());
        detail->cbSize = sizeof(SP_DEVICE_INTERFACE_DETAIL_DATA_W);
        if (!SetupDiGetDeviceInterfaceDetailW(di, &idata, detail, need, &need, nullptr)) continue;
        handle = CreateFileW(detail->DevicePath, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
                             OPEN_EXISTING,
                             FILE_ATTRIBUTE_NORMAL | FILE_FLAG_NO_BUFFERING | FILE_FLAG_OVERLAPPED |
                                 FILE_FLAG_WRITE_THROUGH,
                             nullptr);
        if (handle == INVALID_HANDLE_VALUE) lastError = GetLastError();
    }
    SetupDiDestroyDeviceInfoList(di);
    return handle;
}

// Команда драйверу: вход — 32 байта, выход — одно DWORD. -1 — ошибка или нет ответа за 5 с.
int vddIoctl(HANDLE h, DWORD code, const void* data = nullptr, size_t size = 0) {
    if (h == INVALID_HANDLE_VALUE) return -1;
    BYTE in[32] = {};
    if (data && size) memcpy(in, data, std::min<size_t>(size, sizeof in));
    DWORD out = 0, transferred = 0;
    OVERLAPPED ov{};
    ov.hEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    DeviceIoControl(h, code, in, sizeof in, &out, sizeof out, nullptr, &ov);
    const BOOL ok = GetOverlappedResultEx(h, &ov, &transferred, 5000, FALSE);
    CloseHandle(ov.hEvent);
    return ok ? static_cast<int>(out) : -1;
}

struct PathIds {
    LUID adapterId{};
    UINT32 sourceId = 0;
};

// Все активные дисплеи Parsec: GDI-имя (\\.\DISPLAYn) и идентификаторы источника.
std::vector<std::pair<std::wstring, PathIds>> activeParsecDisplays() {
    std::vector<std::pair<std::wstring, PathIds>> out;
    UINT32 np = 0, nm = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &np, &nm) != ERROR_SUCCESS) return out;
    std::vector<DISPLAYCONFIG_PATH_INFO> paths(np);
    std::vector<DISPLAYCONFIG_MODE_INFO> modes(nm);
    if (QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &np, paths.data(), &nm, modes.data(), nullptr) != ERROR_SUCCESS)
        return out;
    for (UINT32 i = 0; i < np; ++i) {
        DISPLAYCONFIG_TARGET_DEVICE_NAME tgt{};
        tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
        tgt.header.size = sizeof tgt;
        tgt.header.adapterId = paths[i].targetInfo.adapterId;
        tgt.header.id = paths[i].targetInfo.id;
        if (DisplayConfigGetDeviceInfo(&tgt.header) != ERROR_SUCCESS) continue;
        std::wstring devPath = tgt.monitorDevicePath;
        for (auto& c : devPath) c = static_cast<wchar_t>(towupper(c));
        const bool parsec = devPath.find(kVddMonitorId) != std::wstring::npos ||
                            wcscmp(tgt.monitorFriendlyDeviceName, kVddMonitorName) == 0;
        if (!parsec) continue;
        DISPLAYCONFIG_SOURCE_DEVICE_NAME src{};
        src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        src.header.size = sizeof src;
        src.header.adapterId = paths[i].sourceInfo.adapterId;
        src.header.id = paths[i].sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&src.header) != ERROR_SUCCESS) continue;
        PathIds ids;
        ids.adapterId = paths[i].sourceInfo.adapterId;
        ids.sourceId = paths[i].sourceInfo.id;
        out.emplace_back(src.viewGdiDeviceName, ids);
    }
    return out;
}

struct MonitorEnumCtx {
    const std::wstring* device;
    RECT rect;
    bool found;
    RECT others;     // объединение остальных мониторов
    RECT primary;
    bool haveOthers;
};

BOOL CALLBACK monitorEnumProc(HMONITOR m, HDC, LPRECT, LPARAM p) {
    auto* c = reinterpret_cast<MonitorEnumCtx*>(p);
    MONITORINFOEXW mi{};
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(m, &mi)) return TRUE;
    if (*c->device == mi.szDevice) {
        c->rect = mi.rcMonitor;
        c->found = true;
        return TRUE;
    }
    if (mi.dwFlags & MONITORINFOF_PRIMARY) c->primary = mi.rcMonitor;
    if (!c->haveOthers) {
        c->others = mi.rcMonitor;
        c->haveOthers = true;
    } else {
        UnionRect(&c->others, &c->others, &mi.rcMonitor);
    }
    return TRUE;
}

MonitorEnumCtx enumMonitorsFor(const std::wstring& device) {
    MonitorEnumCtx ctx{&device, {}, false, {}, {}, false};
    EnumDisplayMonitors(nullptr, nullptr, monitorEnumProc, reinterpret_cast<LPARAM>(&ctx));
    if (!ctx.haveOthers) ctx.others = ctx.primary;
    return ctx;
}

// Режимы, которые драйвер предлагает для монитора (во всех ориентациях).
struct Candidate {
    DEVMODEW dm{};
    int w = 0;  // размер рабочего стола в этой ориентации
    int h = 0;
    int hz = 0;
};

std::vector<Candidate> listCandidates(const std::wstring& device) {
    std::vector<Candidate> list;
    DEVMODEW dm{};
    dm.dmSize = sizeof dm;
    for (DWORD i = 0; EnumDisplaySettingsExW(device.c_str(), i, &dm, EDS_ROTATEDMODE); ++i) {
        Candidate c;
        c.dm = dm;
        c.w = static_cast<int>(dm.dmPelsWidth);
        c.h = static_cast<int>(dm.dmPelsHeight);
        c.hz = static_cast<int>(dm.dmDisplayFrequency);
        list.push_back(c);
        dm = DEVMODEW{};
        dm.dmSize = sizeof dm;
    }
    // Если драйвер не перечисляет повёрнутые режимы — добавляем их сами (поворот на 90°).
    const size_t n = list.size();
    for (size_t i = 0; i < n; ++i) {
        const Candidate& c = list[i];
        if (c.dm.dmDisplayOrientation != DMDO_DEFAULT || c.w == c.h) continue;
        bool exists = false;
        for (const Candidate& o : list)
            if (o.w == c.h && o.h == c.w && o.hz == c.hz) exists = true;
        if (exists) continue;
        Candidate r = c;
        r.w = c.h;
        r.h = c.w;
        r.dm.dmPelsWidth = static_cast<DWORD>(r.w);
        r.dm.dmPelsHeight = static_cast<DWORD>(r.h);
        r.dm.dmDisplayOrientation = DMDO_90;
        list.push_back(r);
    }
    return list;
}

const Candidate* pickMode(const std::vector<Candidate>& list, int w, int h, int hz, bool& exact) {
    const Candidate* best = nullptr;
    double bestScore = 1e18;
    const double wantAspect = static_cast<double>(w) / h;
    const double wantArea = static_cast<double>(w) * h;
    for (const Candidate& c : list) {
        if (c.w <= 0 || c.h <= 0) continue;
        const bool sameSize = c.w == w && c.h == h;
        double score = 0;
        if (!sameSize) {
            const double aspectErr = std::fabs(static_cast<double>(c.w) / c.h - wantAspect) / wantAspect;
            const double areaErr = std::fabs(static_cast<double>(c.w) * c.h - wantArea) / wantArea;
            score = 1000 + aspectErr * 1000 + areaErr * 100;
        }
        score += std::abs(c.hz - hz) / 1000.0;
        if (c.dm.dmDisplayOrientation != DMDO_DEFAULT) score += 0.0001;  // без поворота — чуть лучше
        if (score < bestScore) {
            bestScore = score;
            best = &c;
        }
    }
    exact = best && best->w == w && best->h == h;
    return best;
}

// Масштаб интерфейса Windows для монитора. Используются недокументированные, но широко известные
// запросы DisplayConfig (-3 — узнать, -4 — задать), тот же механизм, что у «Параметров» Windows.
struct DpiGet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    int32_t minRel;
    int32_t curRel;
    int32_t maxRel;
};
struct DpiSet {
    DISPLAYCONFIG_DEVICE_INFO_HEADER header;
    int32_t rel;
};

bool setDpiScale(const PathIds& ids, int percent) {
    static const int kValues[] = {100, 125, 150, 175, 200, 225, 250, 300, 350, 400, 450, 500};
    DpiGet g{};
    g.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-3);
    g.header.size = sizeof g;
    g.header.adapterId = ids.adapterId;
    g.header.id = ids.sourceId;
    if (DisplayConfigGetDeviceInfo(&g.header) != ERROR_SUCCESS) return false;
    const int recommended = std::abs(g.minRel);
    int target = 0;
    for (int i = 0; i < static_cast<int>(std::size(kValues)); ++i)
        if (std::abs(kValues[i] - percent) < std::abs(kValues[target] - percent)) target = i;
    const int rel = std::clamp(target - recommended, g.minRel, g.maxRel);
    if (rel == g.curRel) return true;
    DpiSet s{};
    s.header.type = static_cast<DISPLAYCONFIG_DEVICE_INFO_TYPE>(-4);
    s.header.size = sizeof s;
    s.header.adapterId = ids.adapterId;
    s.header.id = ids.sourceId;
    s.rel = rel;
    return DisplayConfigSetDeviceInfo(&s.header) == ERROR_SUCCESS;
}

// Свои разрешения драйвера: «2752x2064@60;2064x2752@60».
std::wstring customModesSpec(int w, int h) {
    const int l = std::max(w, h), s = std::min(w, h);
    auto mode = [](int a, int b, int hz) {
        return std::to_wstring(a) + L"x" + std::to_wstring(b) + L"@" + std::to_wstring(hz);
    };
    return mode(l, s, 60) + L";" + mode(l, s, 120) + L";" + mode(s, l, 60) + L";" + mode(s, l, 120);
}

bool runElevated(const std::wstring& params, std::string& err) {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof sei;
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.lpVerb = L"runas";
    sei.lpFile = exe;
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei)) {
        err = GetLastError() == ERROR_CANCELLED ? "запрос администратора отклонён"
                                                : "не удалось запустить с правами администратора";
        return false;
    }
    if (!sei.hProcess) return true;
    WaitForSingleObject(sei.hProcess, 120000);
    DWORD code = 1;
    GetExitCodeProcess(sei.hProcess, &code);
    CloseHandle(sei.hProcess);
    if (code != 0) err = "не удалось записать разрешения (код " + std::to_string(code) + ")";
    return code == 0;
}

std::string driverProblemText(DriverStatus st) {
    switch (st) {
        case DriverStatus::Ok: return "";
        case DriverStatus::NotInstalled:
            return "На ПК не установлен драйвер второго монитора Parsec VDD. "
                   "Окно ComboPad на ПК → «Второй монитор».";
        case DriverStatus::Disabled: return "Драйвер Parsec VDD отключён в диспетчере устройств Windows — включите его.";
        case DriverStatus::RestartRequired: return "Драйвер Parsec VDD установлен — перезагрузите ПК.";
        case DriverStatus::Problem: return "Драйвер Parsec VDD работает с ошибкой — переустановите его.";
    }
    return "";
}

}  // namespace

// ---------------------------------------------------------------- публичное

VirtualDisplay::~VirtualDisplay() {
    {
        std::lock_guard<std::mutex> lk(mu_);
        running_ = false;
        changed_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

void VirtualDisplay::request(const Request& r) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (r.enabled) {
            desired_ = r;
            releaseAt_ = 0;
        } else if (desired_.enabled && releaseAt_ == 0) {
            releaseAt_ = GetTickCount64() + 1500;  // не дёргать монитор при быстром переключении режимов
        }
        changed_ = true;
        if (!running_ && r.enabled) {
            running_ = true;
            thread_ = std::thread([this] { threadMain(); });
        }
    }
    cv_.notify_all();
}

void VirtualDisplay::releaseAfter(int delayMs) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!desired_.enabled) return;
        releaseAt_ = GetTickCount64() + static_cast<ULONGLONG>(delayMs);
        changed_ = true;
    }
    cv_.notify_all();
}

VirtualDisplay::Snapshot VirtualDisplay::snapshot() const {
    std::lock_guard<std::mutex> lk(mu_);
    return snap_;
}

void VirtualDisplay::setSnapshot(State st, const std::string& message) {
    std::lock_guard<std::mutex> lk(mu_);
    if (snap_.state == st && snap_.message == message && snap_.device == device_) return;
    snap_.state = st;
    snap_.message = message;
    snap_.device = device_;
    ++version_;
}

void VirtualDisplay::refreshRect() {
    if (device_.empty()) return;
    const MonitorEnumCtx ctx = enumMonitorsFor(device_);
    if (!ctx.found) return;
    std::lock_guard<std::mutex> lk(mu_);
    if (!EqualRect(&snap_.rect, &ctx.rect)) {
        snap_.rect = ctx.rect;
        ++version_;
    }
}

std::string VirtualDisplay::driverStatusText() {
    switch (queryDriver()) {
        case DriverStatus::Ok: return tr("установлен и работает", "installed and working");
        case DriverStatus::NotInstalled: return tr("не установлен", "not installed");
        case DriverStatus::Disabled: return tr("отключён в диспетчере устройств", "disabled in Device Manager");
        case DriverStatus::RestartRequired: return tr("установлен, нужна перезагрузка ПК", "installed, restart the PC");
        case DriverStatus::Problem: return tr("установлен, но работает с ошибкой", "installed, but not working properly");
    }
    return tr("неизвестно", "unknown");
}

const char* VirtualDisplay::driverStatusCode() {
    switch (queryDriver()) {
        case DriverStatus::Ok: return "ok";
        case DriverStatus::NotInstalled: return "missing";
        case DriverStatus::Disabled: return "disabled";
        case DriverStatus::RestartRequired: return "restart";
        case DriverStatus::Problem: return "problem";
    }
    return "problem";
}

std::string VirtualDisplay::describeModePick(const std::wstring& device, int w, int h, int hz) {
    const std::vector<Candidate> list = listCandidates(device);
    int rotated = 0;
    for (const Candidate& c : list) rotated += c.dm.dmDisplayOrientation != DMDO_DEFAULT ? 1 : 0;
    bool exact = false;
    const Candidate* best = pickMode(list, w, h, hz, exact);
    char buf[256];
    if (!best) {
        snprintf(buf, sizeof buf, "%dx%d@%d: режимов нет", w, h, hz);
    } else {
        snprintf(buf, sizeof buf, "%dx%d@%d -> %dx%d@%d, поворот %lu, %s (всего режимов %zu, из них повёрнутых %d)", w,
                 h, hz, best->w, best->h, best->hz, best->dm.dmDisplayOrientation, exact ? "точно" : "ближайший",
                 list.size(), rotated);
    }
    return buf;
}

bool VirtualDisplay::writeCustomModes(const std::wstring& spec, std::string& err) {
    int index = 0;
    size_t pos = 0;
    while (pos < spec.size() && index < kMaxCustomModes) {
        size_t end = spec.find(L';', pos);
        if (end == std::wstring::npos) end = spec.size();
        const std::wstring item = spec.substr(pos, end - pos);
        pos = end + 1;
        int w = 0, h = 0, hz = 60;
        if (swscanf_s(item.c_str(), L"%dx%d@%d", &w, &h, &hz) < 2 || w <= 0 || h <= 0) continue;
        const std::wstring key = std::wstring(kVddRegKey) + L"\\" + std::to_wstring(index);
        HKEY k = nullptr;
        if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, nullptr, 0, KEY_WRITE | KEY_WOW64_64KEY, nullptr, &k,
                            nullptr) != ERROR_SUCCESS) {
            err = "нет доступа к HKLM\\SOFTWARE\\Parsec\\vdd";
            return false;
        }
        const DWORD values[3] = {static_cast<DWORD>(w), static_cast<DWORD>(h), static_cast<DWORD>(hz)};
        const wchar_t* names[3] = {L"width", L"height", L"hz"};
        for (int i = 0; i < 3; ++i)
            RegSetValueExW(k, names[i], 0, REG_DWORD, reinterpret_cast<const BYTE*>(&values[i]), sizeof(DWORD));
        RegCloseKey(k);
        ++index;
    }
    if (index == 0) {
        err = "пустой список разрешений";
        return false;
    }
    return true;
}

// ---------------------------------------------------------------- поток управления

void VirtualDisplay::keepAliveMain() {
    // Драйвер убирает дисплеи, если его не «пинговать» хотя бы раз в ~100 мс.
    while (keepAliveRunning_) {
        vddIoctl(vdd_, kIoctlUpdate);
        Sleep(50);
    }
}

bool VirtualDisplay::bringUp(const Request& r) {
    setSnapshot(State::Starting, "Подключаю второй монитор…");

    const DriverStatus st = queryDriver();
    if (st != DriverStatus::Ok) {
        setSnapshot(State::Error, driverProblemText(st));
        retryAt_ = GetTickCount64() + 5000;
        return false;
    }
    if (vdd_ == INVALID_HANDLE_VALUE) {
        DWORD err = 0;
        vdd_ = openVdd(err);
        if (vdd_ == INVALID_HANDLE_VALUE) {
            std::string msg = "Нет доступа к драйверу Parsec VDD (ошибка " + std::to_string(err) + ").";
            if (err == ERROR_ACCESS_DENIED) msg += " Запустите ComboPad на ПК от имени администратора.";
            setSnapshot(State::Error, msg);
            retryAt_ = GetTickCount64() + 5000;
            return false;
        }
        keepAliveRunning_ = true;
        keepAlive_ = std::thread([this] { keepAliveMain(); });
    }

    auto addAndFind = [&]() -> bool {
        std::vector<std::wstring> before;
        for (auto& d : activeParsecDisplays()) before.push_back(d.first);
        index_ = vddIoctl(vdd_, kIoctlAdd);
        vddIoctl(vdd_, kIoctlUpdate);
        if (index_ < 0) return false;
        LOG("Второй монитор: драйвер добавил дисплей №%d", index_);
        bool extendTried = false;
        const ULONGLONG deadline = GetTickCount64() + 6000;
        while (GetTickCount64() < deadline && running_) {
            for (auto& d : activeParsecDisplays()) {
                if (std::find(before.begin(), before.end(), d.first) == before.end()) {
                    device_ = d.first;
                    return true;
                }
            }
            // Если Windows не расширила рабочий стол сама (режим «Дублировать») — просим расширить.
            if (!extendTried && GetTickCount64() + 4000 > deadline) {
                SetDisplayConfig(0, nullptr, 0, nullptr, SDC_TOPOLOGY_EXTEND | SDC_APPLY);
                extendTried = true;
            }
            Sleep(100);
        }
        return false;
    };

    if (!addAndFind()) {
        tearDown();
        setSnapshot(State::Error, "Windows не подключила виртуальный монитор. Попробуйте переподключить iPad.");
        retryAt_ = GetTickCount64() + 5000;
        return false;
    }
    LOG("Второй монитор: Windows видит его как %s", logx::toUtf8(device_).c_str());

    bool exact = false;
    applyMode(r, exact);
    if (!exact && !customModesTried_) {
        // Разрешения iPad нет среди режимов драйвера — добавляем (нужны права администратора один раз).
        customModesTried_ = true;
        setSnapshot(State::Starting, "Добавляю разрешение iPad в драйвер — подтвердите запрос Windows на ПК");
        const std::wstring spec = customModesSpec(r.width, r.height);
        std::string err;
        if (runElevated(L"--vdd-modes \"" + spec + L"\"", err)) {
            LOG("Второй монитор: разрешения записаны (%s), переподключаю дисплей", logx::toUtf8(spec).c_str());
            tearDown();
            Sleep(700);
            if (!addAndFind()) {
                tearDown();
                setSnapshot(State::Error, "Windows не подключила виртуальный монитор после настройки.");
                retryAt_ = GetTickCount64() + 5000;
                return false;
            }
            applyMode(r, exact);
            if (!exact) LOG("Второй монитор: драйвер пока не видит новые разрешения — может понадобиться перезагрузка ПК");
        } else {
            LOG("Второй монитор: %s — используем ближайшее доступное разрешение", err.c_str());
        }
    }
    applied_ = r;
    refreshRect();
    setSnapshot(State::Ready, "");
    return true;
}

bool VirtualDisplay::applyMode(const Request& r, bool& exact) {
    exact = false;
    if (device_.empty() || r.width <= 0 || r.height <= 0) return false;
    const std::vector<Candidate> list = listCandidates(device_);
    const Candidate* best = pickMode(list, r.width, r.height, r.hz, exact);
    if (!best) {
        LOG("Второй монитор: драйвер не сообщил ни одного режима");
        return false;
    }

    // Куда поставить монитор относительно остальных.
    const MonitorEnumCtx ctx = enumMonitorsFor(device_);
    POINTL pos{ctx.others.right, ctx.primary.top};
    switch (r.position) {
        case 1: pos = {ctx.others.left - best->w, ctx.primary.top}; break;
        case 2: pos = {ctx.primary.left, ctx.others.top - best->h}; break;
        case 3: pos = {ctx.primary.left, ctx.others.bottom}; break;
        default: break;
    }

    DEVMODEW dm = best->dm;
    dm.dmSize = sizeof dm;
    dm.dmPosition = pos;
    dm.dmFields = DM_PELSWIDTH | DM_PELSHEIGHT | DM_DISPLAYFREQUENCY | DM_DISPLAYORIENTATION | DM_POSITION;
    const LONG rc = ChangeDisplaySettingsExW(device_.c_str(), &dm, nullptr, CDS_UPDATEREGISTRY | CDS_NORESET, nullptr);
    ChangeDisplaySettingsExW(nullptr, nullptr, nullptr, 0, nullptr);
    LOG("Второй монитор: режим %dx%d@%d (поворот %lu), позиция (%ld,%ld)%s — %s", best->w, best->h, best->hz,
        dm.dmDisplayOrientation, pos.x, pos.y, exact ? "" : " [ближайший к iPad]",
        rc == DISP_CHANGE_SUCCESSFUL ? "OK" : ("ошибка " + std::to_string(rc)).c_str());

    if (r.scalePercent > 0) {
        for (auto& d : activeParsecDisplays()) {
            if (d.first == device_) {
                const bool ok = setDpiScale(d.second, r.scalePercent);
                LOG("Второй монитор: масштаб интерфейса %d%% — %s", r.scalePercent, ok ? "OK" : "не удалось");
            }
        }
    }
    return rc == DISP_CHANGE_SUCCESSFUL;
}

void VirtualDisplay::tearDown() {
    if (index_ >= 0 && vdd_ != INVALID_HANDLE_VALUE) {
        const uint16_t be = static_cast<uint16_t>(((index_ & 0xFF) << 8) | ((index_ >> 8) & 0xFF));
        vddIoctl(vdd_, kIoctlRemove, &be, sizeof be);
        vddIoctl(vdd_, kIoctlUpdate);
        LOG("Второй монитор: убран");
    }
    index_ = -1;
    device_.clear();
    applied_ = Request{};
}

void VirtualDisplay::threadMain() {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);  // нужно для запроса прав
    while (true) {
        Request desired;
        ULONGLONG releaseAt = 0;
        {
            std::unique_lock<std::mutex> lk(mu_);
            cv_.wait_for(lk, std::chrono::milliseconds(250), [&] { return changed_ || !running_; });
            changed_ = false;
            if (!running_) break;
            desired = desired_;
            releaseAt = releaseAt_;
        }
        const ULONGLONG now = GetTickCount64();
        const bool want = desired.enabled && !(releaseAt != 0 && now >= releaseAt);

        if (want) {
            if (index_ < 0) {
                if (now >= retryAt_) bringUp(desired);
            } else if (!(desired == applied_)) {
                bool exact = false;
                applyMode(desired, exact);
                applied_ = desired;
                setSnapshot(State::Ready, "");
            }
        } else if (index_ >= 0) {
            tearDown();
            setSnapshot(State::Off, "");
            std::lock_guard<std::mutex> lk(mu_);
            if (releaseAt_ == releaseAt) {  // за это время монитор снова не попросили
                desired_.enabled = false;
                releaseAt_ = 0;
            }
        } else if (!desired.enabled) {
            setSnapshot(State::Off, "");
        }
        if (index_ >= 0) refreshRect();  // пользователь мог передвинуть монитор в «Параметрах»
    }
    tearDown();
    keepAliveRunning_ = false;
    if (keepAlive_.joinable()) keepAlive_.join();
    if (vdd_ != INVALID_HANDLE_VALUE) CloseHandle(vdd_);
    vdd_ = INVALID_HANDLE_VALUE;
    CoUninitialize();
}
