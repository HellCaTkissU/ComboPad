#include "keys.h"

#include "log.h"

namespace {

bool isExtended(WORD vk) {
    switch (vk) {
        case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
        case VK_INSERT: case VK_DELETE: case VK_HOME: case VK_END:
        case VK_PRIOR: case VK_NEXT: case VK_RCONTROL: case VK_RMENU:
        case VK_LWIN: case VK_RWIN: case VK_APPS: case VK_DIVIDE: case VK_NUMLOCK:
            return true;
        default:
            return false;
    }
}

void addKey(std::vector<INPUT>& v, WORD vk, bool up) {
    INPUT in{};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.wScan = static_cast<WORD>(MapVirtualKeyW(vk, MAPVK_VK_TO_VSC));
    in.ki.dwFlags = (up ? KEYEVENTF_KEYUP : 0) | (isExtended(vk) ? KEYEVENTF_EXTENDEDKEY : 0);
    v.push_back(in);
}

void addMods(std::vector<INPUT>& v, uint8_t mods, bool up) {
    const WORD order[4] = {VK_CONTROL, VK_SHIFT, VK_MENU, VK_LWIN};
    const uint8_t bits[4] = {proto::ModCtrl, proto::ModShift, proto::ModAlt, proto::ModWin};
    if (!up) {
        for (int i = 0; i < 4; ++i)
            if (mods & bits[i]) addKey(v, order[i], false);
    } else {
        for (int i = 3; i >= 0; --i)
            if (mods & bits[i]) addKey(v, order[i], true);
    }
}

}  // namespace

void KeySender::send(std::vector<INPUT>& in, const char* what, const proto::ActionEvent& a) {
    if (dry_) {
        LOG("[клавиши] %s mods=0x%X vk=0x%X (%zu событий)", what, a.mods, a.vk, in.size());
        return;
    }
    if (in.empty()) return;
    UINT sent = SendInput(static_cast<UINT>(in.size()), in.data(), sizeof(INPUT));
    if (sent != in.size()) LOG("Клавиши: SendInput передал %u из %zu (ошибка %lu)", sent, in.size(), GetLastError());
}

void KeySender::handle(const proto::ActionEvent& a) {
    std::vector<INPUT> in;
    switch (a.kind) {
        case proto::ActionKind::Tap:
            addMods(in, a.mods, false);
            if (a.vk) {
                addKey(in, a.vk, false);
                addKey(in, a.vk, true);
            }
            addMods(in, a.mods, true);
            send(in, "нажатие", a);
            break;

        case proto::ActionKind::Down:
            for (const Held& h : held_)
                if (h.mods == a.mods && h.vk == a.vk) return;  // уже держим
            addMods(in, a.mods, false);
            if (a.vk) addKey(in, a.vk, false);
            held_.push_back({a.mods, a.vk});
            send(in, "держать", a);
            break;

        case proto::ActionKind::Up:
            for (size_t i = 0; i < held_.size(); ++i) {
                if (held_[i].mods == a.mods && held_[i].vk == a.vk) {
                    if (a.vk) addKey(in, a.vk, true);
                    addMods(in, a.mods, true);
                    held_.erase(held_.begin() + static_cast<std::ptrdiff_t>(i));
                    send(in, "отпустить", a);
                    return;
                }
            }
            break;
    }
}

void KeySender::releaseAll() {
    while (!held_.empty()) {
        Held h = held_.back();
        proto::ActionEvent a;
        a.kind = proto::ActionKind::Up;
        a.mods = h.mods;
        a.vk = h.vk;
        handle(a);
    }
}
