#include "touch_injector.h"

#include <algorithm>
#include <cmath>

#include "log.h"

namespace {

POINT mapPoint(float x, float y, const RECT& rc) {
    x = std::clamp(std::isfinite(x) ? x : 0.5f, 0.0f, 1.0f);
    y = std::clamp(std::isfinite(y) ? y : 0.5f, 0.0f, 1.0f);
    const LONG w = std::max<LONG>(rc.right - rc.left, 1);
    const LONG h = std::max<LONG>(rc.bottom - rc.top, 1);
    POINT p;
    p.x = rc.left + static_cast<LONG>(std::lround(x * static_cast<float>(w - 1)));
    p.y = rc.top + static_cast<LONG>(std::lround(y * static_cast<float>(h - 1)));
    return p;
}

POINTER_TYPE_INFO touchInfo(int slot, POINT pt, POINTER_FLAGS flags) {
    POINTER_TYPE_INFO info{};
    info.type = PT_TOUCH;
    POINTER_TOUCH_INFO& t = info.touchInfo;
    t.pointerInfo.pointerType = PT_TOUCH;
    t.pointerInfo.pointerId = static_cast<UINT32>(slot);
    t.pointerInfo.pointerFlags = flags;
    t.pointerInfo.ptPixelLocation = pt;
    t.touchFlags = TOUCH_FLAG_NONE;
    t.touchMask = TOUCH_MASK_NONE;
    return info;
}

}  // namespace

bool TouchInjector::init(bool dryRun) {
    dry_ = dryRun;
    if (dryRun) return true;
    dev_ = CreateSyntheticPointerDevice(PT_TOUCH, kMaxContacts, POINTER_FEEDBACK_DEFAULT);
    if (!dev_) {
        LOG("Касания: CreateSyntheticPointerDevice не удалось (ошибка %lu)", GetLastError());
        return false;
    }
    return true;
}

void TouchInjector::shutdown() {
    liftAll();
    if (dev_) {
        DestroySyntheticPointerDevice(dev_);
        dev_ = nullptr;
    }
}

bool TouchInjector::inject(std::vector<POINTER_TYPE_INFO>& frame) {
    if (frame.empty()) return true;
    if (dry_) {
        for (const auto& f : frame)
            LOG("[касание] id=%u x=%ld y=%ld флаги=0x%X", f.touchInfo.pointerInfo.pointerId,
                f.touchInfo.pointerInfo.ptPixelLocation.x, f.touchInfo.pointerInfo.ptPixelLocation.y,
                f.touchInfo.pointerInfo.pointerFlags);
        return true;
    }
    if (!dev_) return false;
    if (!InjectSyntheticPointerInput(dev_, frame.data(), static_cast<UINT32>(frame.size()))) {
        if (failures_ < 20 || failures_ % 500 == 0)
            LOG("Касания: ввод не принят Windows (ошибка %lu, касаний %zu)", GetLastError(), frame.size());
        ++failures_;
        return false;
    }
    return true;
}

void TouchInjector::handle(const std::vector<proto::TouchContact>& contacts, const RECT& target) {
    std::vector<POINTER_TYPE_INFO> frame;
    bool seen[kMaxContacts] = {};

    for (const proto::TouchContact& c : contacts) {
        int slot = -1;
        for (int i = 0; i < kMaxContacts; ++i)
            if (slots_[i].used && slots_[i].id == c.id) slot = i;
        const POINT pt = mapPoint(c.x, c.y, target);

        if (c.phase == proto::TouchPhase::Down || (slot < 0 && c.phase == proto::TouchPhase::Move)) {
            if (slot >= 0) {  // повторное «касание» того же пальца — считаем движением
                slots_[slot].pt = pt;
                frame.push_back(touchInfo(slot, pt, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE));
                seen[slot] = true;
                continue;
            }
            for (int i = 0; i < kMaxContacts && slot < 0; ++i)
                if (!slots_[i].used) slot = i;
            if (slot < 0) continue;  // больше 10 пальцев — лишние игнорируем
            slots_[slot] = {true, c.id, pt};
            frame.push_back(touchInfo(slot, pt, POINTER_FLAG_DOWN | POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT));
            seen[slot] = true;
        } else if (slot >= 0 && c.phase == proto::TouchPhase::Move) {
            slots_[slot].pt = pt;
            frame.push_back(touchInfo(slot, pt, POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE));
            seen[slot] = true;
        } else if (slot >= 0) {  // Up / Cancel
            POINTER_FLAGS f = POINTER_FLAG_UP;
            if (c.phase == proto::TouchPhase::Cancel) f |= POINTER_FLAG_CANCELED;
            frame.push_back(touchInfo(slot, slots_[slot].pt, f));
            seen[slot] = true;
            slots_[slot].used = false;
        }
    }

    // Пальцы, о которых iPad перестал сообщать, — поднимаем (иначе Windows «залипнет» в жесте).
    for (int i = 0; i < kMaxContacts; ++i) {
        if (slots_[i].used && !seen[i]) {
            frame.push_back(touchInfo(i, slots_[i].pt, POINTER_FLAG_UP));
            slots_[i].used = false;
        }
    }
    inject(frame);
}

void TouchInjector::liftAll() {
    std::vector<POINTER_TYPE_INFO> frame;
    for (int i = 0; i < kMaxContacts; ++i) {
        if (slots_[i].used) {
            frame.push_back(touchInfo(i, slots_[i].pt, POINTER_FLAG_UP | POINTER_FLAG_CANCELED));
            slots_[i].used = false;
        }
    }
    inject(frame);
}
