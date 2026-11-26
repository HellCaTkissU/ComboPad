#pragma once
// Виртуальный второй монитор через драйвер Parsec VDD.
// Управление драйвером — по открытому описанию проекта parsec-vdd (nomi-san, BSD-2):
// IOCTL «добавить/убрать дисплей» и обязательный «пинг» не реже ~100 мс, иначе драйвер
// сам убирает дисплеи. Это заодно страховка: если ComboPad упадёт, монитор исчезнет сам.

#include <windows.h>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class VirtualDisplay {
public:
    struct Request {
        bool enabled = false;
        int width = 0;          // пиксели экрана iPad в текущей ориентации
        int height = 0;
        int hz = 60;
        int scalePercent = 0;   // масштаб интерфейса Windows; 0 — не трогать
        int position = 0;       // 0 справа, 1 слева, 2 сверху, 3 снизу
        bool operator==(const Request&) const = default;
    };

    enum class State { Off, Starting, Ready, Error };

    struct Snapshot {
        State state = State::Off;
        std::wstring device;  // \\.\DISPLAYn
        RECT rect{};
        std::string message;  // ошибка или ход подключения — для iPad
    };

    ~VirtualDisplay();

    void request(const Request& r);
    void releaseAfter(int delayMs);  // убрать монитор через delayMs, если его снова не попросят

    Snapshot snapshot() const;
    uint32_t version() const { return version_.load(); }

    // Состояние драйвера для меню («установлен», «не установлен», …).
    static std::string driverStatusText();
    // То же для окна программы: "ok", "missing", "disabled", "restart", "problem".
    static const char* driverStatusCode();
    // Запись своих разрешений драйвера (вызывается в копии ComboPad с правами администратора).
    static bool writeCustomModes(const std::wstring& spec, std::string& err);
    // Для проверки: какой режим монитора был бы выбран для экрана w×h (ничего не меняет).
    static std::string describeModePick(const std::wstring& device, int w, int h, int hz);

private:
    void threadMain();
    void keepAliveMain();
    bool bringUp(const Request& r);
    bool applyMode(const Request& r, bool& exact);
    void tearDown();
    void setSnapshot(State st, const std::string& message);
    void refreshRect();

    std::thread thread_;
    std::thread keepAlive_;
    std::atomic<bool> running_{false};
    std::atomic<bool> keepAliveRunning_{false};
    std::atomic<uint32_t> version_{0};

    mutable std::mutex mu_;
    std::condition_variable cv_;
    Request desired_;
    ULONGLONG releaseAt_ = 0;  // 0 — не убирать
    bool changed_ = false;
    Snapshot snap_;

    // Только поток управления.
    HANDLE vdd_ = INVALID_HANDLE_VALUE;
    int index_ = -1;
    std::wstring device_;
    Request applied_;
    bool customModesTried_ = false;
    ULONGLONG retryAt_ = 0;
};
