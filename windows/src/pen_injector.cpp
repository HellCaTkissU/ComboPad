#include "pen_injector.h"

#include <algorithm>
#include <cmath>

#include "log.h"

namespace {

constexpr double kPi = 3.14159265358979323846;

float finiteOr(float v, float def) { return std::isfinite(v) ? v : def; }

POINT mapPoint(float x, float y, const RECT& rc) {
    x = std::clamp(finiteOr(x, 0.5f), 0.0f, 1.0f);
    y = std::clamp(finiteOr(y, 0.5f), 0.0f, 1.0f);
    const LONG w = std::max<LONG>(rc.right - rc.left, 1);
    const LONG h = std::max<LONG>(rc.bottom - rc.top, 1);
    POINT p;
    p.x = rc.left + static_cast<LONG>(std::lround(x * static_cast<float>(w - 1)));
    p.y = rc.top + static_cast<LONG>(std::lround(y * static_cast<float>(h - 1)));
    return p;
}

// Вектор «от кончика к хвосту» ручки: (cos(alt)·cos(az), cos(alt)·sin(az), sin(alt)),
// ось Y экрана направлена вниз. Windows: tiltX > 0 — хвост наклонён вправо,
// tiltY > 0 — хвост наклонён к пользователю (вниз по экрану).
void tiltFrom(float altitude, float azimuth, INT32& tx, INT32& ty) {
    const double alt = finiteOr(altitude, static_cast<float>(kPi / 2));
    const double az = finiteOr(azimuth, 0.0f);
    const double vx = std::cos(alt) * std::cos(az);
    const double vy = std::cos(alt) * std::sin(az);
    const double vz = std::sin(alt);
    tx = std::clamp(static_cast<INT32>(std::lround(std::atan2(vx, vz) * 180.0 / kPi)), -90, 90);
    ty = std::clamp(static_cast<INT32>(std::lround(std::atan2(vy, vz) * 180.0 / kPi)), -90, 90);
}

UINT32 rotationFrom(float roll) {
    double deg = std::fmod(finiteOr(roll, 0.0f) * 180.0 / kPi, 360.0);
    if (deg < 0) deg += 360.0;
    return static_cast<UINT32>(std::lround(deg)) % 360;
}

UINT32 pressureFrom(float p) {
    p = std::clamp(finiteOr(p, 0.0f), 0.0f, 1.0f);
    return std::clamp<UINT32>(static_cast<UINT32>(std::lround(p * 1024.0f)), 1, 1024);
}

}  // namespace

bool PenInjector::init(const Config& cfg) {
    cfg_ = cfg;
    if (cfg.dryRun) {
        LOG("Перо: пробный режим — события только пишутся в журнал");
        return true;
    }
    POINTER_FEEDBACK_MODE mode = POINTER_FEEDBACK_INDIRECT;
    if (cfg.feedback == Feedback::Default) mode = POINTER_FEEDBACK_DEFAULT;
    if (cfg.feedback == Feedback::None) mode = POINTER_FEEDBACK_NONE;
    dev_ = CreateSyntheticPointerDevice(PT_PEN, 1, mode);
    if (!dev_) {
        LOG("Перо: CreateSyntheticPointerDevice не удалось (ошибка %lu). Нужна Windows 10 1809 или новее",
            GetLastError());
        return false;
    }
    LOG("Перо: виртуальное перо Windows Ink создано");
    return true;
}

void PenInjector::shutdown() {
    lift();
    if (dev_) {
        DestroySyntheticPointerDevice(dev_);
        dev_ = nullptr;
    }
}

bool PenInjector::inject(POINTER_FLAGS flags, const State& s, const char* what) {
    ++injected_;
    if (cfg_.dryRun) {
        LOG("[перо] %-6s x=%ld y=%ld нажим=%u наклон=(%d,%d) поворот=%u флаги=0x%X перо=0x%X", what, s.pt.x,
            s.pt.y, s.pressure, s.tiltX, s.tiltY, s.rotation, flags, s.penFlags);
        return true;
    }
    if (!dev_) return false;

    POINTER_TYPE_INFO info{};
    info.type = PT_PEN;
    POINTER_PEN_INFO& pen = info.penInfo;
    pen.pointerInfo.pointerType = PT_PEN;
    pen.pointerInfo.pointerId = 0;
    pen.pointerInfo.pointerFlags = flags;
    pen.pointerInfo.ptPixelLocation = s.pt;
    pen.penFlags = s.penFlags;
    pen.penMask = PEN_MASK_PRESSURE | PEN_MASK_ROTATION | PEN_MASK_TILT_X | PEN_MASK_TILT_Y;
    pen.pressure = s.pressure;
    pen.rotation = s.rotation;
    pen.tiltX = s.tiltX;
    pen.tiltY = s.tiltY;

    if (!InjectSyntheticPointerInput(dev_, &info, 1)) {
        const DWORD err = GetLastError();
        if (failures_ < 20 || failures_ % 500 == 0)
            LOG("Перо: ввод «%s» не принят Windows (ошибка %lu, флаги 0x%X)", what, err, flags);
        ++failures_;
        return false;
    }
    return true;
}

void PenInjector::handle(const proto::PenEvent& e, const RECT& target) {
    State s;
    s.pt = mapPoint(e.x, e.y, target);
    tiltFrom(e.altitude, e.azimuth, s.tiltX, s.tiltY);
    if (cfg_.invertTiltX) s.tiltX = -s.tiltX;
    if (cfg_.invertTiltY) s.tiltY = -s.tiltY;
    s.rotation = rotationFrom(e.roll);

    const bool eraser = (e.buttons & proto::PenEraser) != 0;
    const bool barrel = (e.buttons & proto::PenBarrel) != 0;
    auto penFlags = [&](bool contact) {
        UINT32 f = PEN_FLAG_NONE;
        if (barrel) f |= PEN_FLAG_BARREL;
        if (eraser) {
            f |= PEN_FLAG_INVERTED;  // «перевёрнутое перо» — так Windows понимает ластик
            if (contact) f |= PEN_FLAG_ERASER;
        }
        return f;
    };
    auto hoverAt = [&](const State& base, const char* what) {
        State h = base;
        h.pressure = 0;
        h.penFlags = penFlags(false);
        inject(POINTER_FLAG_INRANGE | POINTER_FLAG_UPDATE, h, what);
        inRange_ = true;
    };
    auto liftContact = [&](const State& at) {
        State u = at;
        u.pressure = 0;
        u.penFlags = penFlags(false);
        inject(POINTER_FLAG_INRANGE | POINTER_FLAG_UP, u, "up");
        inContact_ = false;
        inRange_ = true;
    };

    switch (e.phase) {
        case proto::PenPhase::Hover:
            if (inContact_) liftContact(last_);  // потерялось «отрыв» — поднимаем перо
            hoverAt(s, "hover");
            break;

        case proto::PenPhase::Down:
        case proto::PenPhase::Move:
            if (!inContact_) {
                if (!inRange_) hoverAt(s, "enter");  // Windows ждёт «перо в зоне» перед касанием
                s.pressure = pressureFrom(e.pressure);
                s.penFlags = penFlags(true);
                inject(POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_DOWN, s, "down");
                inContact_ = true;
                inRange_ = true;
            } else {
                s.pressure = pressureFrom(e.pressure);
                s.penFlags = penFlags(true);
                inject(POINTER_FLAG_INRANGE | POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE, s, "move");
            }
            break;

        case proto::PenPhase::Up:
        case proto::PenPhase::Cancel:
            if (inContact_) liftContact(s);
            break;

        case proto::PenPhase::HoverExit:
            if (inContact_) liftContact(s);
            if (inRange_) {
                State x = s;
                x.pressure = 0;
                x.penFlags = 0;
                inject(POINTER_FLAG_UPDATE, x, "exit");  // без INRANGE — перо ушло из зоны
                inRange_ = false;
            }
            break;
    }
    last_ = s;
}

void PenInjector::lift() {
    if (inContact_) {
        State u = last_;
        u.pressure = 0;
        u.penFlags = 0;
        inject(POINTER_FLAG_INRANGE | POINTER_FLAG_UP, u, "up");
        inContact_ = false;
        inRange_ = true;
    }
    if (inRange_) {
        State x = last_;
        x.pressure = 0;
        x.penFlags = 0;
        inject(POINTER_FLAG_UPDATE, x, "exit");
        inRange_ = false;
    }
}
