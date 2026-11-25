#pragma once
// Сочетания клавиш от iPad (отмена, повтор, удержание Пробела/Alt и т. п.).

#include <windows.h>

#include <cstdint>
#include <vector>

#include "protocol.h"

class KeySender {
public:
    void setDryRun(bool dry) { dry_ = dry; }
    void handle(const proto::ActionEvent& a);
    void releaseAll();  // отпустить всё, что держится (при обрыве связи)

private:
    struct Held {
        uint8_t mods;
        uint16_t vk;
    };
    void send(std::vector<INPUT>& in, const char* what, const proto::ActionEvent& a);

    bool dry_ = false;
    std::vector<Held> held_;
};
