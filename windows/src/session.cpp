#include "session.h"

#include <algorithm>

#include "lang.h"
#include "log.h"
#include "mdns.h"
#include "net.h"
#include "protocol.h"
#include "usbmux.h"

namespace {

std::string computerName() {
    wchar_t buf[MAX_COMPUTERNAME_LENGTH + 1];
    DWORD n = MAX_COMPUTERNAME_LENGTH + 1;
    if (GetComputerNameW(buf, &n)) return logx::toUtf8(std::wstring(buf, n));
    return "ПК";
}

// Если от iPad ничего не приходит столько времени — считаем связь потерянной.
// iPad присылает Ping раз в секунду.
constexpr ULONGLONG kSilenceTimeoutMs = 5000;

// Имя программы активного окна («photoshop.exe») — для профилей кнопок на iPad.
// Панель задач и рабочий стол пропускаем: клик по ним не должен сбрасывать профиль.
std::string foregroundExe() {
    HWND w = GetForegroundWindow();
    if (!w) return {};
    wchar_t cls[64] = {};
    GetClassNameW(w, cls, 64);
    if (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
        wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 || wcscmp(cls, L"ComboPadTrayWindow") == 0)
        return {};
    DWORD pid = 0;
    GetWindowThreadProcessId(w, &pid);
    if (!pid || pid == GetCurrentProcessId()) return {};
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!p) return {};
    wchar_t path[1024];
    DWORD n = 1024;
    std::string result;
    if (QueryFullProcessImageNameW(p, 0, path, &n)) {
        std::wstring s(path, n);
        const size_t slash = s.find_last_of(L"\\/");
        if (slash != std::wstring::npos) s = s.substr(slash + 1);
        for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
        result = logx::toUtf8(s);
    }
    CloseHandle(p);
    return result;
}

// Окно «Код совпадает?» на ПК. Показывается в своём потоке, чтобы связь с iPad не ждала:
// если на iPad нажмут «Отмена», окно закроется само.
class ConfirmDialog {
public:
    ~ConfirmDialog() { close(); }

    void show(const std::wstring& text) {
        thread_ = std::thread([this, text] {
            tid_ = GetCurrentThreadId();
            const int r = MessageBoxW(nullptr, text.c_str(), tr(L"ComboPad — новый iPad", L"ComboPad — new iPad"),
                                      MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2 | MB_TOPMOST | MB_SETFOREGROUND);
            answer_ = r == IDYES ? IDYES : IDNO;
        });
    }
    void preset(int answer) { answer_ = answer; }  // проверки без окна
    int answer() const { return answer_.load(); }  // 0 — ещё не ответили

    void close() {
        if (!thread_.joinable()) return;
        // Нажать «Нет» за пользователя: окно закроется, поток завершится.
        while (answer_.load() == 0) {
            const DWORD tid = tid_.load();
            if (tid) EnumThreadWindows(tid, &ConfirmDialog::pressNo, 0);
            Sleep(30);
        }
        thread_.join();
    }

private:
    static BOOL CALLBACK pressNo(HWND w, LPARAM) {
        PostMessageW(w, WM_COMMAND, MAKEWPARAM(IDNO, BN_CLICKED), 0);
        return TRUE;
    }
    std::thread thread_;
    std::atomic<DWORD> tid_{0};
    std::atomic<int> answer_{0};
};

std::string peerIp(SOCKET s) {
    sockaddr_storage peer{};
    int plen = sizeof peer;
    char ip[64] = {};
    if (getpeername(s, reinterpret_cast<sockaddr*>(&peer), &plen) == 0 && peer.ss_family == AF_INET)
        inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(&peer)->sin_addr, ip, sizeof ip);
    return ip;
}

crypto::Bytes concat(const char* label, std::initializer_list<const crypto::Bytes*> parts) {
    crypto::Bytes d(label, label + strlen(label));
    for (const crypto::Bytes* p : parts) d.insert(d.end(), p->begin(), p->end());
    return d;
}

}  // namespace

void Session::start(const Options& opt, HWND notifyWnd, UINT notifyMsg) {
    opt_ = opt;
    notifyWnd_ = notifyWnd;
    notifyMsg_ = notifyMsg;
    stopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    running_ = true;
    thread_ = std::thread([this] { threadMain(); });
}

void Session::stop() {
    if (!running_.exchange(false)) return;
    SetEvent(stopEvent_);
    if (thread_.joinable()) thread_.join();
    CloseHandle(stopEvent_);
    stopEvent_ = nullptr;
}

void Session::setTarget(const RECT& rc, const std::wstring& name, const std::wstring& device) {
    {
        std::lock_guard<std::mutex> lk(mu_);
        target_ = rc;
        targetName_ = name;
        targetDevice_ = device;
    }
    ++targetVersion_;
}

void Session::effectiveTarget(RECT& rc, std::wstring& name, std::wstring& device) const {
    if (overrideActive_) {
        rc = overrideRect_;
        name = L"iPad — второй монитор";
        device = overrideDevice_;
    } else {
        rc = target_;
        name = targetName_;
        device = targetDevice_;
    }
}

std::wstring Session::targetName() const {
    std::lock_guard<std::mutex> lk(mu_);
    RECT rc;
    std::wstring name, device;
    effectiveTarget(rc, name, device);
    return name;
}

VideoTarget Session::videoTarget() const {
    std::lock_guard<std::mutex> lk(mu_);
    VideoTarget t;
    std::wstring name;
    effectiveTarget(t.rc, name, t.device);
    return t;
}

bool Session::virtualDisplayActive() const {
    std::lock_guard<std::mutex> lk(mu_);
    return overrideActive_;
}

std::wstring Session::virtualDisplayText() const {
    const VirtualDisplay::Snapshot s = vdisp_.snapshot();
    switch (s.state) {
        case VirtualDisplay::State::Ready:
            return tr(L"Второй монитор: iPad, ", L"Second monitor: iPad, ") +
                   std::to_wstring(s.rect.right - s.rect.left) + L"×" +
                   std::to_wstring(s.rect.bottom - s.rect.top);
        case VirtualDisplay::State::Starting: return tr(L"Второй монитор: подключается…", L"Second monitor: connecting…");
        case VirtualDisplay::State::Error:
            // Сообщение написано для iPad (по-русски) — на ПК показать на языке программы.
            return tr(L"Второй монитор: ", L"Second monitor: ") + logx::fromUtf8(lang::fromRu(s.message));
        case VirtualDisplay::State::Off: break;
    }
    return L"";
}

// Состояние виртуального монитора -> цель пера/видео и сообщение для iPad.
void Session::syncVirtualDisplay(SOCKET s) {
    const VirtualDisplay::Snapshot snap = vdisp_.snapshot();
    bool changed = false;
    bool wanted = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        wanted = displayWanted_;
        const bool active = wanted && snap.state == VirtualDisplay::State::Ready && !snap.device.empty() &&
                            snap.rect.right > snap.rect.left && snap.rect.bottom > snap.rect.top;
        if (active != overrideActive_ ||
            (active && (!EqualRect(&overrideRect_, &snap.rect) || overrideDevice_ != snap.device))) {
            overrideActive_ = active;
            overrideRect_ = snap.rect;
            overrideDevice_ = snap.device;
            changed = true;
        }
    }
    if (changed) {
        ++targetVersion_;
        if (notifyWnd_) PostMessageW(notifyWnd_, notifyMsg_, 0, 0);
    }
    if (s == INVALID_SOCKET || !wanted) return;

    uint8_t code = 0;
    std::string text;
    if (snap.state == VirtualDisplay::State::Error) {
        code = 1;
        text = snap.message;
    } else if (snap.state == VirtualDisplay::State::Starting) {
        code = 2;
        text = snap.message;
    }
    const std::string key = std::to_string(code) + text;
    if (key != vdispStatusSent_) {
        vdispStatusSent_ = key;
        if (code != 0) sendLocked(s, proto::makeVideoStatus(code, text));
    }
}

bool Session::sendLocked(SOCKET s, const std::vector<uint8_t>& msg) {
    std::lock_guard<std::mutex> lk(sendMu_);
    if (!secure_) return net::sendAll(s, msg.data(), msg.size());
    // Wi-Fi: данные сообщения шифруются, номер сообщения — в nonce.
    if (msg.size() < proto::kHeaderSize) return false;
    crypto::Bytes enc;
    if (!sendKey_.seal(sendCtr_++, msg[0], msg.data() + proto::kHeaderSize, msg.size() - proto::kHeaderSize, enc))
        return false;
    const uint32_t len = static_cast<uint32_t>(enc.size());
    const uint8_t hdr[proto::kHeaderSize] = {msg[0], static_cast<uint8_t>(msg[1] | proto::FlagEncrypted),
                                             static_cast<uint8_t>(len), static_cast<uint8_t>(len >> 8),
                                             static_cast<uint8_t>(len >> 16), static_cast<uint8_t>(len >> 24)};
    return net::sendAll(s, hdr, sizeof hdr) && net::sendAll(s, enc.data(), enc.size());
}

LinkStats Session::stats() const {
    LinkStats s;
    s.connected = state_.load() == LinkState::Connected;
    s.wifi = wifiLink_.load();
    s.connectedAt = connectedAt_.load();
    s.penEvents = penEvents_.load();
    s.videoWanted = videoWanted_.load();
    s.video = video_.stats();
    std::lock_guard<std::mutex> lk(mu_);
    s.peer = peer_;
    s.displayWanted = displayWanted_;
    s.app = lastApp_;
    return s;
}

std::wstring Session::peerName() const {
    std::lock_guard<std::mutex> lk(mu_);
    return peer_;
}

void Session::setState(LinkState st) {
    if (state_.exchange(st) != st && notifyWnd_) PostMessageW(notifyWnd_, notifyMsg_, 0, 0);
}

bool Session::sleepMs(DWORD ms) { return WaitForSingleObject(stopEvent_, ms) == WAIT_TIMEOUT; }

void Session::note(const std::string& msg) {
    if (msg == lastNote_) return;  // одинаковые сообщения раз в секунду не нужны в журнале
    lastNote_ = msg;
    LOG("%s", msg.c_str());
}

void Session::threadMain() {
    PenInjector::Config pc;
    pc.dryRun = opt_.dryRun;
    pc.feedback = opt_.feedback;
    pc.invertTiltX = opt_.invertTiltX;
    pc.invertTiltY = opt_.invertTiltY;
    pen_.init(pc);
    touch_.init(opt_.dryRun);
    keys_.setDryRun(opt_.dryRun);

    while (running_) {
        SOCKET s = acquire();
        if (s == INVALID_SOCKET) {
            if (!sleepMs(1000)) break;
            continue;
        }
        runConnection(s);
        if (!sleepMs(300)) break;
    }
    pen_.shutdown();
    touch_.shutdown();
}

SOCKET Session::acquire() {
    std::string err;
    wifiLink_ = false;

    if (!opt_.tcpHost.empty()) {
        SOCKET s = net::connectTcp(opt_.tcpHost, opt_.tcpPort, 1500, err);
        if (s == INVALID_SOCKET) {
            setState(LinkState::AppNotRunning);
            note("Сеть: нет связи с " + opt_.tcpHost + ":" + std::to_string(opt_.tcpPort) + " — " + err);
        } else {
            note("Сеть: соединение с " + opt_.tcpHost + " установлено");
            wifiLink_ = !opt_.insecureTcp;  // по сети — только с проверкой «свой — чужой»
        }
        return s;
    }

    // Сначала кабель.
    LinkState usbState = LinkState::NoService;
    std::string usbNote;
    std::vector<usbmux::Device> devices;
    if (!usbmux::listDevices(opt_.usbmuxPort, devices, err)) {
        usbNote = "USB: " + err;
    } else {
        // Сначала устройства по кабелю, потом — по сети (синхронизация по Wi-Fi в iTunes).
        std::stable_partition(devices.begin(), devices.end(),
                              [](const usbmux::Device& d) { return d.connectionType == "USB"; });
        if (devices.empty()) {
            usbState = LinkState::NoDevice;
            usbNote = "USB: iPad не найден (кабель не подключён или на iPad не нажато «Доверять»)";
        } else {
            std::string lastErr;
            for (const usbmux::Device& d : devices) {
                int code = -1;
                SOCKET s = usbmux::connectToDevice(opt_.usbmuxPort, d.id, opt_.devicePort, code, err);
                if (s != INVALID_SOCKET) {
                    note("USB: соединение с устройством " + std::to_string(d.id) + " (" + d.connectionType + ", " +
                         d.serial + ") установлено");
                    return s;
                }
                lastErr = "устройство " + std::to_string(d.id) + " (" + d.connectionType + "): " + err;
            }
            usbState = LinkState::AppNotRunning;
            usbNote = "USB: " + lastErr;
        }
    }

    // Кабеля нет — ищем в сети Wi-Fi свой iPad или iPad, который ждёт привязки по коду.
    crypto::Pairing pair;
    const bool paired = wifiAuto_ && crypto::loadPairing(pair);
    if (wifiAuto_) {
        SOCKET s = tryWifi();
        if (s != INVALID_SOCKET) {
            wifiLink_ = true;
            return s;
        }
    }
    setState(paired && usbState != LinkState::AppNotRunning ? LinkState::NotFound : usbState);
    note(usbNote);
    return INVALID_SOCKET;
}

SOCKET Session::tryWifi() {
    crypto::Pairing pair;
    const bool paired = crypto::loadPairing(pair);
    using Candidate = std::pair<std::string, uint16_t>;
    std::vector<Candidate> mine, pairing;  // свой iPad; iPad, который ждёт привязки по коду
    auto add = [](std::vector<Candidate>& list, const std::string& ip, uint16_t port) {
        if (std::find(list.begin(), list.end(), Candidate(ip, port)) == list.end()) list.emplace_back(ip, port);
    };
    if (paired && !pair.lastIp.empty()) add(mine, pair.lastIp, opt_.devicePort);
    const ULONGLONG now = GetTickCount64();
    if (now >= nextMdns_) {
        nextMdns_ = now + 5000;  // поиск в сети — не чаще раза в 5 секунд
        for (const mdns::Service& svc : mdns::browse("_combopad._tcp.local", 700, opt_.mdnsTestPort)) {
            const uint16_t port = svc.port ? svc.port : opt_.devicePort;
            const auto id = svc.txt.find("id");
            if (id == svc.txt.end()) {
                if (paired) add(mine, svc.ipv4, port);  // без TXT — пробуем, только если есть привязка
                continue;
            }
            if (paired && id->second == pair.deviceId) {
                add(mine, svc.ipv4, port);
            } else {
                const auto p = svc.txt.find("pair");
                if (p != svc.txt.end() && p->second == "1" && !pairingBlocked(id->second))
                    add(pairing, svc.ipv4, port);
            }
        }
    }
    for (const std::vector<Candidate>* list : {&mine, &pairing}) {
        for (const Candidate& c : *list) {
            std::string err;
            SOCKET s = net::connectTcp(c.first, c.second, 600, err);
            if (s != INVALID_SOCKET) {
                note("Wi-Fi: соединение с " + c.first + ":" + std::to_string(c.second) + " установлено" +
                     (list == &pairing ? " (iPad ждёт привязки по коду)" : ""));
                return s;
            }
        }
    }
    return INVALID_SOCKET;
}

bool Session::pairingBlocked(const std::string& id) const {
    const auto it = pairBlockedUntil_.find(id);
    return it != pairBlockedUntil_.end() && GetTickCount64() < it->second;
}

void Session::blockPairing(const std::string& id, ULONGLONG ms) { pairBlockedUntil_[id] = GetTickCount64() + ms; }

bool Session::readFrame(SOCKET s, uint8_t& type, std::vector<uint8_t>& payload, int timeoutMs) {
    uint8_t hdr[proto::kHeaderSize];
    if (!net::recvExact(s, hdr, sizeof hdr, timeoutMs)) return false;
    const uint32_t len = proto::readLE32(hdr + 2);
    if (len > 4096) return false;  // на этапе знакомства сообщения маленькие
    payload.resize(len);
    if (len && !net::recvExact(s, payload.data(), len, timeoutMs)) return false;
    type = hdr[0];
    return true;
}

// Проверка «свой — чужой» по Wi-Fi и включение шифрования.
bool Session::handshake(SOCKET s) {
    uint8_t type = 0;
    std::vector<uint8_t> payload;
    if (!readFrame(s, type, payload, 4000) || type != static_cast<uint8_t>(proto::Msg::AuthHello)) {
        LOG("Wi-Fi: iPad не начал защищённое соединение (старая версия приложения?)");
        return false;
    }
    proto::Reader r(payload);
    const crypto::Bytes nonceI = r.bytes(16);
    const std::string id = r.str();
    if (!r.ok()) return false;
    // Поля, добавленные позже: флаги и имя iPad (у старых версий их нет).
    uint8_t flags = r.u8();
    std::string ipadName = r.str();
    if (!r.ok()) {
        flags = 0;
        ipadName.clear();
    }

    crypto::Pairing pair;
    const bool paired = crypto::loadPairing(pair);
    if (!paired || id != pair.deviceId) {
        if (!(flags & proto::AuthWantsPairing)) {
            LOG(paired ? "Wi-Fi: ответил другой iPad — его нужно привязать (кабелем или кодом)"
                       : "Wi-Fi: iPad ещё не привязан — подключите его кабелем или нажмите на iPad "
                         "«Подключить ПК по Wi-Fi»");
            return false;
        }
        if (pairingBlocked(id)) return false;
        setState(LinkState::Pairing);
        const bool ok = pairByCode(s, id, ipadName, pair);
        setState(LinkState::Connecting);
        if (!ok) return false;
    }

    crypto::Bytes nonceP(16);
    crypto::random(nonceP.data(), nonceP.size());
    const crypto::Bytes proof = crypto::hmacSha256(pair.secret, concat("combopad-pc", {&nonceI, &nonceP}));
    if (!sendLocked(s, proto::makeAuthProof(nonceP, proof))) return false;
    if (!readFrame(s, type, payload, 4000) || type != static_cast<uint8_t>(proto::Msg::AuthOk)) {
        LOG("Wi-Fi: iPad не подтвердил ключ (возможно, привязка устарела — привяжите iPad заново)");
        return false;
    }
    const crypto::Bytes expected = crypto::hmacSha256(pair.secret, concat("combopad-ipad", {&nonceP, &nonceI}));
    if (!crypto::equalConstTime(payload, expected)) {
        LOG("Wi-Fi: iPad не прошёл проверку — соединение закрыто");
        return false;
    }
    if (!sendKey_.init(crypto::hmacSha256(pair.secret, concat("combopad-key-pc", {&nonceI, &nonceP}))) ||
        !recvKey_.init(crypto::hmacSha256(pair.secret, concat("combopad-key-ipad", {&nonceI, &nonceP}))))
        return false;
    sendCtr_ = recvCtr_ = 0;
    secure_ = true;

    // Запомнить адрес iPad — в следующий раз найдём сразу.
    const std::string ip = peerIp(s);
    if (!ip.empty() && pair.lastIp != ip) {
        pair.lastIp = ip;
        crypto::savePairing(pair);
    }
    LOG("Wi-Fi: защищённое соединение установлено (AES-256-GCM)");
    return true;
}

// Привязка по коду (PROTOCOL.md, «Привязка по коду»): обмен ключами ECDH, одинаковый код на двух экранах,
// подтверждение на ПК и на iPad. Успех — в out секрет iPad для Wi-Fi (уже сохранён).
bool Session::pairByCode(SOCKET s, const std::string& id, const std::string& ipadName, crypto::Pairing& out) {
    const std::string shownName = ipadName.empty() ? "iPad" : ipadName;
    LOG("Wi-Fi: iPad «%s» просит привязку по коду", shownName.c_str());
    auto fail = [&](const char* why, ULONGLONG blockMs) {
        LOG("Wi-Fi: привязка не состоялась — %s", why);
        blockPairing(id, blockMs);
        return false;
    };
    constexpr ULONGLONG kRetry = 30 * 1000;        // сбой — можно снова через 30 с
    constexpr ULONGLONG kRefused = 10 * 60 * 1000;  // отказ или подделка — 10 минут тишины

    crypto::EcdhP256 ecdh;
    if (!ecdh.generate()) return fail("не удалось создать ключ (Windows CNG)", kRetry);
    const crypto::Bytes& pkP = ecdh.publicKey();
    if (!sendLocked(s, proto::makePairRequest(pkP, computerName()))) return fail("ошибка отправки", kRetry);

    uint8_t type = 0;
    std::vector<uint8_t> p;
    if (!readFrame(s, type, p, 10000)) return fail("iPad не ответил", kRetry);
    if (type == static_cast<uint8_t>(proto::Msg::PairCancel)) return fail("отменено на iPad", kRetry);
    if (type != static_cast<uint8_t>(proto::Msg::PairCommit) || p.size() < 97)
        return fail("неожиданный ответ iPad", kRetry);
    const crypto::Bytes pkI(p.begin(), p.begin() + 65);
    const crypto::Bytes commit(p.begin() + 65, p.begin() + 97);

    crypto::Bytes nP(16);
    crypto::random(nP.data(), nP.size());
    if (!sendLocked(s, proto::makePairNonce(nP))) return fail("ошибка отправки", kRetry);
    if (!readFrame(s, type, p, 10000)) return fail("iPad не ответил", kRetry);
    if (type == static_cast<uint8_t>(proto::Msg::PairCancel)) return fail("отменено на iPad", kRetry);
    if (type != static_cast<uint8_t>(proto::Msg::PairReveal) || p.size() < 16)
        return fail("неожиданный ответ iPad", kRetry);
    const crypto::Bytes nI(p.begin(), p.begin() + 16);

    // iPad обязался своим числом до того, как увидел число ПК, — подогнать код он не может.
    if (!crypto::equalConstTime(crypto::hmacSha256(nI, concat("combopad-commit", {&pkI, &pkP})), commit))
        return fail("iPad не прошёл проверку (обязательство не совпало)", kRefused);
    crypto::Bytes z;
    if (!ecdh.agree(pkI, z)) return fail("неверный ключ iPad", kRefused);

    const crypto::Bytes digest = crypto::sha256(concat("combopad-code", {&pkI, &pkP, &nI, &nP}));
    const crypto::Bytes pairKey = crypto::hmacSha256(z, concat("combopad-pair-key", {&pkI, &pkP, &nI, &nP}));
    SecureZeroMemory(z.data(), z.size());
    if (digest.size() != 32 || pairKey.size() != 32) return fail("ошибка шифрования", kRetry);
    const uint32_t codeNum = ((uint32_t(digest[0]) << 24) | (uint32_t(digest[1]) << 16) |
                              (uint32_t(digest[2]) << 8) | uint32_t(digest[3])) % 1000000u;
    wchar_t code[16];
    swprintf_s(code, L"%03u %03u", codeNum / 1000, codeNum % 1000);
    LOG("Wi-Fi: код привязки %s — сравните с кодом на iPad", logx::toUtf8(code).c_str());

    crypto::Pairing old;
    const bool hadOther = crypto::loadPairing(old) && old.deviceId != id;
    std::wstring text =
        lang::english()
            ? L"iPad “" + logx::fromUtf8(shownName) +
                  L"” wants to connect to this computer over Wi-Fi.\n\n"
                  L"Code:   " + std::wstring(code) +
                  L"\n\nDoes the iPad show the same code right now?\n"
                  L"Click “Yes” only if the codes match. Then confirm the code on the iPad too."
            : L"iPad «" + logx::fromUtf8(shownName) +
                  L"» хочет подключиться к этому компьютеру по Wi-Fi.\n\n"
                  L"Код:   " + std::wstring(code) +
                  L"\n\nНа экране iPad сейчас такой же код?\n"
                  L"Нажмите «Да», только если коды совпадают. Потом подтвердите код и на iPad.";
    if (hadOther)
        text += tr(L"\n\nРанее привязанный iPad будет забыт (по кабелю он продолжит работать).",
                   L"\n\nThe previously paired iPad will be forgotten (it will keep working over the cable).");

    // Окно с кодом: в окне программы, а если его нет — обычное окно Windows.
    ConfirmDialog dialog;
    PairPrompt* prompt = nullptr;
    if (opt_.pairTestAnswer) {
        dialog.preset(opt_.pairTestAnswer == 1 ? IDYES : IDNO);
    } else if (PairPrompt* pp = pairPrompt_.load(); pp && pp->show(logx::fromUtf8(shownName), code, hadOther, 120)) {
        prompt = pp;
    } else {
        dialog.show(text);
    }
    struct PromptCloser {
        PairPrompt* p;
        ~PromptCloser() {
            if (p) p->close();
        }
    } closer{prompt};

    // Ждём оба подтверждения: «Да» на ПК и секрет от iPad (он приходит после «Совпадает» на iPad).
    bool userYes = false;
    crypto::Pairing got;
    const ULONGLONG deadline = GetTickCount64() + 120 * 1000;
    while (true) {
        if (!running_) return false;  // окно закроется в деструкторе
        const int answer = prompt ? prompt->answer() : dialog.answer();
        if (answer == IDNO) {
            sendLocked(s, proto::makePairCancel("отклонено на ПК"));
            return fail("отклонено на ПК", kRefused);
        }
        if (answer == IDYES && !userYes) {
            userYes = true;
            LOG("Wi-Fi: код подтверждён на ПК%s", got.valid() ? "" : ", ждём подтверждения на iPad");
        }
        if (userYes && got.valid()) break;
        if (GetTickCount64() > deadline) {
            sendLocked(s, proto::makePairCancel("время вышло"));
            return fail("время на подтверждение вышло", kRetry);
        }
        const int ready = net::waitReadable(s, 200);
        if (ready == 0) continue;
        if (ready < 0 || !readFrame(s, type, p, 5000)) return fail("соединение прервано", kRetry);
        if (type == static_cast<uint8_t>(proto::Msg::PairCancel)) return fail("отменено на iPad", kRetry);
        if (type != static_cast<uint8_t>(proto::Msg::PairSecret) || got.valid()) continue;
        crypto::AesGcm box;
        crypto::Bytes plain;
        if (!box.init(pairKey) || !box.open(0, type, p.data(), p.size(), plain))
            return fail("секрет iPad не прошёл проверку шифрования", kRefused);
        proto::Reader rd(plain);
        got.secret = rd.bytes(32);
        got.deviceId = rd.str();
        SecureZeroMemory(plain.data(), plain.size());
        if (!rd.ok() || got.deviceId != id || !got.valid()) return fail("повреждённый секрет iPad", kRefused);
        if (!userYes) LOG("Wi-Fi: код подтверждён на iPad, ждём подтверждения на ПК");
    }

    got.lastIp = peerIp(s);
    if (!crypto::savePairing(got)) return fail("не удалось сохранить привязку", kRetry);
    pairBlockedUntil_.erase(id);
    LOG("Wi-Fi: iPad «%s» привязан по коду%s", shownName.c_str(), hadOther ? " (прежний iPad забыт)" : "");
    out = got;
    return true;
}

bool Session::sendDisplayConfig(SOCKET s) {
    RECT rc;
    std::wstring name, device;
    {
        std::lock_guard<std::mutex> lk(mu_);
        effectiveTarget(rc, name, device);
    }
    const auto w = static_cast<uint32_t>(std::max<LONG>(rc.right - rc.left, 1));
    const auto h = static_cast<uint32_t>(std::max<LONG>(rc.bottom - rc.top, 1));
    return sendLocked(s, proto::makeDisplayConfig(w, h, logx::toUtf8(name)));
}

void Session::runConnection(SOCKET s) {
    net::setNoDelay(s);
    setState(LinkState::Connecting);
    penEvents_ = 0;
    videoWanted_ = false;
    connectedAt_ = 0;
    secure_ = false;
    if (wifiLink_ && !handshake(s)) {
        net::closeSocket(s);
        secure_ = false;
        sendKey_.reset();
        recvKey_.reset();
        setState(LinkState::NotFound);
        return;
    }

    uint32_t sentVersion = targetVersion_.load();
    if (!sendLocked(s, proto::makeHello(computerName())) || !sendDisplayConfig(s)) {
        LOG("Связь: не удалось отправить приветствие");
        net::closeSocket(s);
        return;
    }

    // Видео живёт в своём потоке; пока iPad не попросит — молчит.
    video_.setControl(proto::VideoControl{});
    video_.setTarget(videoTarget());
    video_.start([this, s](const std::vector<uint8_t>& msg) { return sendLocked(s, msg); });

    std::vector<uint8_t> buf;
    buf.reserve(1 << 16);
    std::vector<uint8_t> chunk(1 << 16);
    ULONGLONG lastRx = GetTickCount64();
    const char* reason = "приложение закрыто";
    vdispSeen_ = UINT32_MAX;  // сразу сверить состояние виртуального монитора
    vdispStatusSent_.clear();
    {
        std::lock_guard<std::mutex> lk(mu_);
        lastApp_.clear();
    }
    std::string sentApp;
    ULONGLONG nextAppCheck = 0;

    while (running_) {
        if (vdisp_.version() != vdispSeen_) {
            vdispSeen_ = vdisp_.version();
            syncVirtualDisplay(s);
        }
        // Активная программа — iPad переключает профиль кнопок.
        if (state_ == LinkState::Connected && GetTickCount64() >= nextAppCheck) {
            nextAppCheck = GetTickCount64() + 300;
            const std::string app = foregroundExe();
            if (!app.empty() && app != sentApp) {
                sentApp = app;
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    lastApp_ = app;
                }
                if (!sendLocked(s, proto::makeAppInfo(app))) {
                    reason = "ошибка отправки";
                    break;
                }
            }
        }
        const uint32_t v = targetVersion_.load();
        if (v != sentVersion) {
            sentVersion = v;
            video_.setTarget(videoTarget());
            if (!sendDisplayConfig(s)) {
                reason = "ошибка отправки";
                break;
            }
        }

        const int n = net::recvSome(s, chunk.data(), chunk.size(), 50);
        if (n == -2) {
            if (GetTickCount64() - lastRx > kSilenceTimeoutMs) {
                reason = "iPad молчит больше 5 секунд";
                break;
            }
            continue;
        }
        if (n == 0) break;
        if (n < 0) {
            reason = "ошибка соединения";
            break;
        }
        lastRx = GetTickCount64();
        buf.insert(buf.end(), chunk.begin(), chunk.begin() + n);

        size_t off = 0;
        bool bad = false;
        while (buf.size() - off >= proto::kHeaderSize) {
            const uint8_t type = buf[off];
            const uint32_t len = proto::readLE32(&buf[off + 2]);
            if (len > proto::kMaxPayload) {
                reason = "повреждённые данные";
                bad = true;
                break;
            }
            if (buf.size() - off < proto::kHeaderSize + len) break;
            const uint8_t flags = buf[off + 1];
            const auto begin = buf.begin() + static_cast<std::ptrdiff_t>(off + proto::kHeaderSize);
            std::vector<uint8_t> payload(begin, begin + len);
            off += proto::kHeaderSize + len;
            if (secure_) {
                // По Wi-Fi принимаются только зашифрованные сообщения с правильным номером.
                crypto::Bytes plain;
                if (!(flags & proto::FlagEncrypted) ||
                    !recvKey_.open(recvCtr_++, type, payload.data(), payload.size(), plain)) {
                    reason = "сообщение не прошло проверку шифрования";
                    bad = true;
                    break;
                }
                payload.swap(plain);
            } else if (flags & proto::FlagEncrypted) {
                reason = "неожиданное зашифрованное сообщение";
                bad = true;
                break;
            }
            if (!handleFrame(s, type, payload)) {
                reason = "ошибка отправки";
                bad = true;
                break;
            }
        }
        if (bad) break;
        buf.erase(buf.begin(), buf.begin() + static_cast<std::ptrdiff_t>(off));
    }

    pen_.lift();
    touch_.liftAll();
    keys_.releaseAll();
    shutdown(s, SD_BOTH);  // разблокирует отправку видео, если она ждёт
    video_.stop();
    net::closeSocket(s);
    secure_ = false;
    sendKey_.reset();
    recvKey_.reset();
    {
        std::lock_guard<std::mutex> lk(mu_);
        peer_.clear();
        if (displayWanted_) {
            // Монитор поживёт ещё 15 с: при коротком сбое кабеля окна не разъедутся по экранам.
            vdisp_.releaseAfter(15000);
            displayWanted_ = false;
        }
    }
    syncVirtualDisplay(INVALID_SOCKET);  // перо снова управляет монитором из меню
    lastNote_.clear();
    videoWanted_ = false;
    connectedAt_ = 0;
    LOG("Связь: отключено (%s). Событий пера за сеанс: %llu", reason,
        static_cast<unsigned long long>(penEvents_.load()));
    if (running_) setState(LinkState::Connecting);
}

bool Session::handleFrame(SOCKET s, uint8_t type, const std::vector<uint8_t>& payload) {
    switch (static_cast<proto::Msg>(type)) {
        case proto::Msg::Hello: {
            proto::Reader r(payload);
            const uint16_t version = r.u16();
            const std::string name = r.str();
            {
                std::lock_guard<std::mutex> lk(mu_);
                peer_ = logx::fromUtf8(name.empty() ? "iPad" : name);
            }
            LOG("Связь: подключён «%s», версия протокола %u", name.c_str(), version);
            connectedAt_ = GetTickCount64();
            if (version != proto::kVersion)
                LOG("Связь: версии протокола различаются (ПК %u, iPad %u) — обновите обе части", proto::kVersion,
                    version);
            setState(LinkState::Connected);
            return true;
        }
        case proto::Msg::Pen: {
            proto::PenEvent e;
            if (!proto::parsePen(payload, e)) return true;  // повреждённое событие — пропускаем
            RECT rc;
            {
                std::lock_guard<std::mutex> lk(mu_);
                std::wstring name, device;
                effectiveTarget(rc, name, device);
            }
            ++penEvents_;
            pen_.handle(e, rc);
            return true;
        }
        case proto::Msg::Touch: {
            std::vector<proto::TouchContact> contacts;
            if (!proto::parseTouch(payload, contacts)) return true;
            RECT rc;
            {
                std::lock_guard<std::mutex> lk(mu_);
                std::wstring name, device;
                effectiveTarget(rc, name, device);
            }
            touch_.handle(contacts, rc);
            return true;
        }
        case proto::Msg::Action: {
            proto::ActionEvent a;
            if (proto::parseAction(payload, a)) keys_.handle(a);
            return true;
        }
        case proto::Msg::Ping: {
            proto::Reader r(payload);
            return sendLocked(s, proto::makePong(r.u64()));
        }
        case proto::Msg::VideoControl: {
            proto::VideoControl c;
            if (proto::parseVideoControl(payload, c)) {
                LOG("Видео: iPad просит %s, область %ux%u, %u к/с, %u кбит/с", c.enabled ? "включить" : "выключить",
                    c.maxWidth, c.maxHeight, c.fps, c.bitrateKbps);
                video_.setControl(c);
                videoWanted_ = c.enabled;
            }
            return true;
        }
        case proto::Msg::KeyframeRequest:
            video_.requestKeyframe();
            return true;
        case proto::Msg::PairInfo: {
            // Привязка для Wi-Fi принимается только по кабелю.
            if (wifiLink_) return true;
            proto::Reader r(payload);
            crypto::Pairing p;
            p.secret = r.bytes(32);
            p.deviceId = r.str();
            p.lastIp = r.str();
            if (!r.ok() || !p.valid()) return true;
            crypto::Pairing old;
            const bool had = crypto::loadPairing(old);
            if (!had || old.deviceId != p.deviceId || old.secret != p.secret || old.lastIp != p.lastIp) {
                if (crypto::savePairing(p))
                    LOG("Wi-Fi: iPad привязан%s (адрес в сети: %s)", had ? " заново" : "",
                        p.lastIp.empty() ? "нет Wi-Fi" : p.lastIp.c_str());
            }
            return true;
        }
        case proto::Msg::DisplayRequest: {
            proto::DisplayRequest d;
            if (!proto::parseDisplayRequest(payload, d)) return true;
            LOG("Второй монитор: iPad просит %s %ux%u@%u, масштаб %u%%, позиция %u",
                d.enabled ? "включить" : "выключить", d.width, d.height, d.hz, d.scalePercent, d.position);
            VirtualDisplay::Request r;
            r.enabled = d.enabled && d.width >= 320 && d.height >= 240;
            r.width = d.width;
            r.height = d.height;
            r.hz = d.hz >= 100 ? 120 : 60;
            r.scalePercent = d.scalePercent;
            r.position = d.position;
            {
                std::lock_guard<std::mutex> lk(mu_);
                displayWanted_ = r.enabled;
            }
            if (r.enabled || vdisp_.snapshot().state != VirtualDisplay::State::Off) vdisp_.request(r);
            vdispSeen_ = UINT32_MAX;  // пересчитать цель и сообщение для iPad
            vdispStatusSent_.clear();
            return true;
        }
        default:
            return true;  // неизвестные сообщения (от будущих версий) пропускаем
    }
}
