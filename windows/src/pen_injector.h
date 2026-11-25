#pragma once
// Виртуальное перо Windows Ink: превращает события Apple Pencil в настоящее перо Windows
// (нажим, наклон, вращение, наведение, ластик, кнопка пера).

#include <windows.h>

#include <cstdint>

#include "protocol.h"

class PenInjector {
public:
    enum class Feedback { Default, Indirect, None };

    struct Config {
        bool dryRun = false;  // только писать в журнал, ничего не вводить
        Feedback feedback = Feedback::Indirect;
        bool invertTiltX = false;
        bool invertTiltY = false;
    };

    bool init(const Config& cfg);
    void shutdown();

    // target — область экрана (в физических пикселях), которой управляет перо.
    void handle(const proto::PenEvent& e, const RECT& target);

    // Поднять перо и вывести его из зоны (при обрыве связи).
    void lift();

    uint64_t injectedCount() const { return injected_; }

private:
    struct State {
        POINT pt{};
        UINT32 pressure = 0;
        INT32 tiltX = 0;
        INT32 tiltY = 0;
        UINT32 rotation = 0;
        UINT32 penFlags = 0;
    };

    bool inject(POINTER_FLAGS flags, const State& s, const char* what);

    Config cfg_;
    HSYNTHETICPOINTERDEVICE dev_ = nullptr;
    bool inRange_ = false;
    bool inContact_ = false;
    State last_;
    uint32_t failures_ = 0;
    uint64_t injected_ = 0;
};
