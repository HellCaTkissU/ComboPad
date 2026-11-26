#pragma once
// Связь с iPad: ищет iPad (через службу Apple или напрямую по сети), держит соединение,
// раздаёт события перу и клавиатуре. Работает в своём потоке.

#include <winsock2.h>
#include <windows.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "crypto.h"
#include "keys.h"
#include "pen_injector.h"
#include "touch_injector.h"
#include "vdisplay.h"
#include "video.h"

enum class LinkState {
    Starting,
    NoService,      // нет службы Apple Mobile Device (не установлен iTunes)
    NoDevice,       // служба есть, iPad не подключён или не доверяет ПК
    AppNotRunning,  // iPad есть, но ComboPad на нём не открыт
    NotFound,       // iPad привязан для Wi-Fi, но не найден ни по кабелю, ни в сети
    Pairing,        // привязка iPad по коду: ждём, пока пользователь сравнит коды
    Connecting,
    Connected,
};

struct Options {
    bool dryRun = false;
    bool console = false;
    std::string tcpHost;  // если задан — подключение напрямую по сети, без службы Apple
    uint16_t tcpPort = 47800;
    uint16_t usbmuxPort = 27015;
    uint16_t devicePort = 47800;
    PenInjector::Feedback feedback = PenInjector::Feedback::Indirect;
    bool invertTiltX = false;
    bool invertTiltY = false;
    bool insecureTcp = false;   // только для проверок: --tcp без защиты
    uint16_t mdnsTestPort = 0;  // только для проверок: поиск iPad на 127.0.0.1:порт
    int pairTestAnswer = 0;     // только для проверок: 0 — спросить, 1 — «Да», 2 — «Нет» без окна
};

// Окно «Код совпадает?» для привязки по Wi-Fi. Если программа его не даёт — обычное окно Windows.
class PairPrompt {
public:
    virtual ~PairPrompt() = default;
    // Показать код. false — показать негде (тогда спросим обычным окном).
    virtual bool show(const std::wstring& ipadName, const std::wstring& code, bool replacesOther, int seconds) = 0;
    virtual int answer() = 0;  // 0 — ещё не ответили, IDYES, IDNO
    virtual void close() = 0;  // убрать окно (ответ больше не нужен)
};

// Для окна программы: что сейчас происходит на связи.
struct LinkStats {
    bool connected = false;
    bool wifi = false;
    std::wstring peer;
    ULONGLONG connectedAt = 0;  // GetTickCount64 начала сеанса
    uint64_t penEvents = 0;
    bool videoWanted = false;   // iPad просит видео («Зеркало» или «Монитор»)
    bool displayWanted = false; // iPad просит второй монитор
    VideoStreamer::Stats video;
    std::string app;            // активная программа на ПК (для профилей кнопок)
};

class Session {
public:
    void start(const Options& opt, HWND notifyWnd, UINT notifyMsg);
    void stop();

    // device — \\.\DISPLAYn выбранного монитора (пусто — «все мониторы»).
    void setTarget(const RECT& rc, const std::wstring& name, const std::wstring& device);
    std::wstring targetName() const;
    VideoTarget videoTarget() const;

    LinkState state() const { return state_.load(); }
    std::wstring peerName() const;

    // Для меню: что с виртуальным вторым монитором (пусто — не используется).
    std::wstring virtualDisplayText() const;
    bool virtualDisplayActive() const;

    bool viaWifi() const { return wifiLink_.load(); }
    LinkStats stats() const;
    VirtualDisplay::Snapshot virtualDisplay() const { return vdisp_.snapshot(); }
    void setPairPrompt(PairPrompt* p) { pairPrompt_ = p; }
    void setWifiAuto(bool on) { wifiAuto_ = on; }
    bool wifiAuto() const { return wifiAuto_.load(); }

private:
    SOCKET tryWifi();
    bool handshake(SOCKET s);
    bool pairByCode(SOCKET s, const std::string& id, const std::string& ipadName, crypto::Pairing& out);
    bool pairingBlocked(const std::string& id) const;
    void blockPairing(const std::string& id, ULONGLONG ms);
    bool readFrame(SOCKET s, uint8_t& type, std::vector<uint8_t>& payload, int timeoutMs);
    void syncVirtualDisplay(SOCKET s);
    void effectiveTarget(RECT& rc, std::wstring& name, std::wstring& device) const;  // под mu_
    void threadMain();
    SOCKET acquire();
    void runConnection(SOCKET s);
    bool handleFrame(SOCKET s, uint8_t type, const std::vector<uint8_t>& payload);
    bool sendDisplayConfig(SOCKET s);
    bool sendLocked(SOCKET s, const std::vector<uint8_t>& msg);  // из любого потока
    void setState(LinkState st);
    bool sleepMs(DWORD ms);  // false — пора завершаться
    void note(const std::string& msg);

    Options opt_;
    HWND notifyWnd_ = nullptr;
    UINT notifyMsg_ = 0;
    HANDLE stopEvent_ = nullptr;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<LinkState> state_{LinkState::Starting};

    mutable std::mutex mu_;
    RECT target_{0, 0, 1920, 1080};
    std::wstring targetName_;
    std::wstring targetDevice_;
    std::wstring peer_;
    std::atomic<uint32_t> targetVersion_{0};

    // Виртуальный монитор, пока он нужен iPad, заменяет выбранный в меню монитор.
    bool displayWanted_ = false;
    bool overrideActive_ = false;
    RECT overrideRect_{};
    std::wstring overrideDevice_;
    uint32_t vdispSeen_ = 0;
    std::string vdispStatusSent_;

    std::mutex sendMu_;  // видео и ответы сессии пишут в один сокет по очереди
    PenInjector pen_;
    TouchInjector touch_;
    KeySender keys_;
    VideoStreamer video_;
    VirtualDisplay vdisp_;
    std::string lastApp_;  // активная программа, о которой уже сказали iPad (под mu_ для чтения снаружи)
    std::string lastNote_;
    std::atomic<uint64_t> penEvents_{0};
    std::atomic<ULONGLONG> connectedAt_{0};
    std::atomic<bool> videoWanted_{false};
    std::atomic<PairPrompt*> pairPrompt_{nullptr};

    // Wi-Fi
    std::atomic<bool> wifiLink_{false};  // текущее соединение — по сети (нужна защита)
    std::atomic<bool> wifiAuto_{true};   // искать iPad по Wi-Fi, если кабеля нет
    ULONGLONG nextMdns_ = 0;
    std::map<std::string, ULONGLONG> pairBlockedUntil_;  // id iPad -> до какого времени не предлагать привязку
    bool secure_ = false;                // сообщения шифруются (после проверки «свой — чужой»)
    crypto::AesGcm sendKey_;
    crypto::AesGcm recvKey_;
    uint64_t sendCtr_ = 0;
    uint64_t recvCtr_ = 0;
};
