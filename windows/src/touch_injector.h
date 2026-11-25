#pragma once
// Пальцы с iPad как настоящий сенсорный экран Windows (до 10 касаний).
// Так программы сами двигают, масштабируют и поворачивают холст двумя пальцами —
// плавно и «родными» жестами (Photoshop, Krita, Clip Studio Paint это умеют).

#include <windows.h>

#include <cstdint>
#include <vector>

#include "protocol.h"

class TouchInjector {
public:
    bool init(bool dryRun);
    void shutdown();

    // Все активные касания одним сообщением (так требует Windows: каждый «кадр» касаний целиком).
    void handle(const std::vector<proto::TouchContact>& contacts, const RECT& target);
    void liftAll();

private:
    struct Slot {
        bool used = false;
        uint32_t id = 0;
        POINT pt{};
    };
    static constexpr int kMaxContacts = 10;

    bool inject(std::vector<POINTER_TYPE_INFO>& frame);

    HSYNTHETICPOINTERDEVICE dev_ = nullptr;
    bool dry_ = false;
    Slot slots_[kMaxContacts];
    uint32_t failures_ = 0;
};
