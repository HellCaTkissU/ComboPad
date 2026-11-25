#pragma once
// Протокол ComboPad между iPad и ПК (описание — в PROTOCOL.md).
// Каждое сообщение: [тип: 1 байт][флаги: 1 байт][длина данных: 4 байта][данные].
// Все числа — little-endian. Лишние байты в конце данных игнорируются
// (так новые версии смогут добавлять поля, не ломая старые).

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace proto {

constexpr uint16_t kVersion = 2;
constexpr uint16_t kDefaultPort = 47800;
constexpr size_t kHeaderSize = 6;
constexpr uint32_t kMaxPayload = 1u << 20;  // iPad -> ПК (видео идёт в обратную сторону)

enum class Msg : uint8_t {
    Hello = 0x01,            // оба направления: версия + имя устройства
    DisplayConfig = 0x02,    // ПК -> iPad: размер области, которой управляет перо
    VideoControl = 0x03,     // iPad -> ПК: включить/выключить видео, размер, частота, битрейт
    KeyframeRequest = 0x04,  // iPad -> ПК: нужен опорный кадр (после ошибки декодера)
    DisplayRequest = 0x05,   // iPad -> ПК: нужен ли виртуальный второй монитор и какой
    PairInfo = 0x06,         // iPad -> ПК (только по кабелю): секрет для Wi-Fi, id iPad, его адрес в сети
    AuthHello = 0x07,        // iPad -> ПК (Wi-Fi, первое сообщение): случайное число iPad + id
    AuthProof = 0x08,        // ПК -> iPad: случайное число ПК + доказательство знания секрета
    AuthOk = 0x09,           // iPad -> ПК: ответное доказательство; дальше всё шифруется
    PairRequest = 0x0A,      // ПК -> iPad: привязка по коду — открытый ключ ПК + имя ПК
    PairCommit = 0x0B,       // iPad -> ПК: открытый ключ iPad + обязательство
    PairNonce = 0x0C,        // ПК -> iPad: случайное число ПК
    PairReveal = 0x0D,       // iPad -> ПК: случайное число iPad (раскрытие обязательства)
    PairSecret = 0x0E,       // iPad -> ПК: секрет для Wi-Fi, зашифрованный ключом привязки
    PairCancel = 0x0F,       // оба направления: привязка отменена
    Pen = 0x10,              // iPad -> ПК: событие пера
    Touch = 0x11,            // iPad -> ПК: касания пальцев (все активные в одном сообщении)
    Action = 0x20,           // iPad -> ПК: сочетание клавиш
    Ping = 0x30,             // iPad -> ПК
    Pong = 0x31,             // ПК -> iPad (эхо времени из Ping)
    VideoFormat = 0x40,      // ПК -> iPad: параметры видеопотока
    VideoFrame = 0x41,       // ПК -> iPad: кадр H.264 (Annex B)
    CursorShape = 0x42,      // ПК -> iPad: картинка курсора (BGRA, premultiplied)
    CursorPos = 0x43,        // ПК -> iPad: положение курсора
    VideoStatus = 0x44,      // ПК -> iPad: состояние/ошибка видео
    AppInfo = 0x46,          // ПК -> iPad: активная программа (для профилей кнопок)
};

enum class TouchPhase : uint8_t { Down = 1, Move = 2, Up = 3, Cancel = 4 };

struct TouchContact {
    uint32_t id = 0;
    TouchPhase phase = TouchPhase::Move;
    float x = 0, y = 0;  // 0..1 в области
};

struct DisplayRequest {
    bool enabled = false;
    uint16_t width = 0;   // экран iPad в пикселях, в текущей ориентации
    uint16_t height = 0;
    uint8_t hz = 60;
    uint16_t scalePercent = 0;  // масштаб интерфейса Windows; 0 — не менять
    uint8_t position = 0;       // 0 справа, 1 слева, 2 сверху, 3 снизу от остальных мониторов
};

enum : uint8_t { FlagEncrypted = 1 << 0 };  // в байте флагов заголовка: данные зашифрованы (Wi-Fi)
enum : uint8_t { VideoCodecH264 = 1 };
enum : uint8_t { FrameKey = 1 << 0, FrameRefresh = 1 << 1 };

struct VideoControl {
    bool enabled = false;
    uint16_t maxWidth = 0;   // размер области на iPad в пикселях (0 — без ограничения)
    uint16_t maxHeight = 0;
    uint8_t fps = 60;
    uint32_t bitrateKbps = 20000;
    bool operator==(const VideoControl&) const = default;
};

enum class PenPhase : uint8_t { Hover = 0, Down = 1, Move = 2, Up = 3, Cancel = 4, HoverExit = 5 };

enum : uint8_t { PenEraser = 1 << 0, PenBarrel = 1 << 1 };

enum class ActionKind : uint8_t { Tap = 0, Down = 1, Up = 2 };

enum : uint8_t { ModCtrl = 1 << 0, ModShift = 1 << 1, ModAlt = 1 << 2, ModWin = 1 << 3 };

struct PenEvent {
    uint32_t seq = 0;
    uint64_t timeUs = 0;
    PenPhase phase = PenPhase::Hover;
    uint8_t buttons = 0;
    float x = 0, y = 0;     // 0..1 внутри области
    float pressure = 0;     // 0..1 (кривая нажима уже применена на iPad)
    float altitude = 0;     // радианы: 0 — ручка лежит, pi/2 — стоит вертикально
    float azimuth = 0;      // радианы, в координатах экрана iPad (ось Y вниз)
    float roll = 0;         // радианы, вращение Pencil Pro вокруг своей оси
    float hoverZ = 0;       // 0..1, высота наведения
};

struct ActionEvent {
    ActionKind kind = ActionKind::Tap;
    uint8_t mods = 0;
    uint16_t vk = 0;  // виртуальный код клавиши Windows
};

class Writer {
public:
    std::vector<uint8_t> bytes;
    void u8(uint8_t v) { bytes.push_back(v); }
    void u16(uint16_t v) { put(v, 2); }
    void u32(uint32_t v) { put(v, 4); }
    void u64(uint64_t v) { put(v, 8); }
    void f32(float v) {
        uint32_t u;
        std::memcpy(&u, &v, 4);
        u32(u);
    }
    void str(const std::string& s) {
        size_t n = s.size() > 65535 ? 65535 : s.size();
        u16(static_cast<uint16_t>(n));
        bytes.insert(bytes.end(), s.begin(), s.begin() + static_cast<std::ptrdiff_t>(n));
    }

private:
    void put(uint64_t v, int n) {
        for (int i = 0; i < n; ++i) bytes.push_back(static_cast<uint8_t>(v >> (8 * i)));
    }
};

class Reader {
public:
    Reader(const uint8_t* p, size_t n) : p_(p), n_(n) {}
    explicit Reader(const std::vector<uint8_t>& v) : p_(v.data()), n_(v.size()) {}
    bool ok() const { return ok_; }
    uint8_t u8() { return static_cast<uint8_t>(take(1)); }
    uint16_t u16() { return static_cast<uint16_t>(take(2)); }
    uint32_t u32() { return static_cast<uint32_t>(take(4)); }
    uint64_t u64() { return take(8); }
    float f32() {
        uint32_t u = u32();
        float f;
        std::memcpy(&f, &u, 4);
        return f;
    }
    std::string str() {
        size_t n = u16();
        if (!ok_ || pos_ + n > n_) {
            ok_ = false;
            return {};
        }
        std::string s(reinterpret_cast<const char*>(p_ + pos_), n);
        pos_ += n;
        return s;
    }
    std::vector<uint8_t> bytes(size_t n) {
        if (!ok_ || pos_ + n > n_) {
            ok_ = false;
            return {};
        }
        std::vector<uint8_t> v(p_ + pos_, p_ + pos_ + n);
        pos_ += n;
        return v;
    }

private:
    uint64_t take(size_t k) {
        if (!ok_ || pos_ + k > n_) {
            ok_ = false;
            return 0;
        }
        uint64_t v = 0;
        for (size_t i = 0; i < k; ++i) v |= uint64_t(p_[pos_ + i]) << (8 * i);
        pos_ += k;
        return v;
    }
    const uint8_t* p_;
    size_t n_;
    size_t pos_ = 0;
    bool ok_ = true;
};

inline uint32_t readLE32(const uint8_t* p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}

inline std::vector<uint8_t> frame(Msg type, const std::vector<uint8_t>& payload) {
    Writer w;
    w.u8(static_cast<uint8_t>(type));
    w.u8(0);
    w.u32(static_cast<uint32_t>(payload.size()));
    w.bytes.insert(w.bytes.end(), payload.begin(), payload.end());
    return w.bytes;
}

inline std::vector<uint8_t> makeHello(const std::string& name) {
    Writer w;
    w.u16(kVersion);
    w.str(name);
    return frame(Msg::Hello, w.bytes);
}

inline std::vector<uint8_t> makeDisplayConfig(uint32_t width, uint32_t height, const std::string& name) {
    Writer w;
    w.u32(width);
    w.u32(height);
    w.str(name);
    return frame(Msg::DisplayConfig, w.bytes);
}

inline std::vector<uint8_t> makePong(uint64_t t) {
    Writer w;
    w.u64(t);
    return frame(Msg::Pong, w.bytes);
}

inline bool parsePen(const std::vector<uint8_t>& payload, PenEvent& e) {
    Reader r(payload);
    e.seq = r.u32();
    e.timeUs = r.u64();
    uint8_t phase = r.u8();
    e.buttons = r.u8();
    e.x = r.f32();
    e.y = r.f32();
    e.pressure = r.f32();
    e.altitude = r.f32();
    e.azimuth = r.f32();
    e.roll = r.f32();
    e.hoverZ = r.f32();
    if (!r.ok() || phase > static_cast<uint8_t>(PenPhase::HoverExit)) return false;
    e.phase = static_cast<PenPhase>(phase);
    return true;
}

inline bool parseAction(const std::vector<uint8_t>& payload, ActionEvent& a) {
    Reader r(payload);
    uint8_t kind = r.u8();
    a.mods = r.u8();
    a.vk = r.u16();
    if (!r.ok() || kind > static_cast<uint8_t>(ActionKind::Up)) return false;
    a.kind = static_cast<ActionKind>(kind);
    return true;
}

inline bool parseTouch(const std::vector<uint8_t>& payload, std::vector<TouchContact>& out) {
    out.clear();
    Reader r(payload);
    const uint8_t count = r.u8();
    for (uint8_t i = 0; i < count && r.ok(); ++i) {
        TouchContact c;
        c.id = r.u32();
        const uint8_t ph = r.u8();
        c.x = r.f32();
        c.y = r.f32();
        if (ph < 1 || ph > 4) return false;
        c.phase = static_cast<TouchPhase>(ph);
        out.push_back(c);
    }
    return r.ok();
}

inline bool parseVideoControl(const std::vector<uint8_t>& payload, VideoControl& v) {
    Reader r(payload);
    v.enabled = r.u8() != 0;
    v.maxWidth = r.u16();
    v.maxHeight = r.u16();
    v.fps = r.u8();
    v.bitrateKbps = r.u32();
    return r.ok();
}

inline bool parseDisplayRequest(const std::vector<uint8_t>& payload, DisplayRequest& d) {
    Reader r(payload);
    d.enabled = r.u8() != 0;
    d.width = r.u16();
    d.height = r.u16();
    d.hz = r.u8();
    d.scalePercent = r.u16();
    d.position = r.u8();
    return r.ok();
}

inline std::vector<uint8_t> makeVideoFormat(uint16_t width, uint16_t height, uint16_t srcWidth, uint16_t srcHeight,
                                            const std::string& capture, const std::string& encoder) {
    Writer w;
    w.u8(VideoCodecH264);
    w.u16(width);
    w.u16(height);
    w.u16(srcWidth);
    w.u16(srcHeight);
    w.str(capture);
    w.str(encoder);
    return frame(Msg::VideoFormat, w.bytes);
}

// Кадр собирается сразу целиком, без лишнего копирования больших данных.
inline std::vector<uint8_t> makeVideoFrame(uint32_t frameNo, uint64_t timeUs, uint8_t flags,
                                           const std::vector<uint8_t>& annexB) {
    Writer w;
    w.u8(static_cast<uint8_t>(Msg::VideoFrame));
    w.u8(0);
    w.u32(static_cast<uint32_t>(13 + annexB.size()));
    w.u32(frameNo);
    w.u64(timeUs);
    w.u8(flags);
    w.bytes.reserve(w.bytes.size() + annexB.size());
    w.bytes.insert(w.bytes.end(), annexB.begin(), annexB.end());
    return w.bytes;
}

inline std::vector<uint8_t> makeCursorShape(uint16_t width, uint16_t height, uint16_t hotX, uint16_t hotY,
                                            const std::vector<uint8_t>& bgraPremultiplied) {
    Writer w;
    w.u16(width);
    w.u16(height);
    w.u16(hotX);
    w.u16(hotY);
    w.bytes.insert(w.bytes.end(), bgraPremultiplied.begin(), bgraPremultiplied.end());
    return frame(Msg::CursorShape, w.bytes);
}

inline std::vector<uint8_t> makeCursorPos(float x, float y, bool visible) {
    Writer w;
    w.f32(x);
    w.f32(y);
    w.u8(visible ? 1 : 0);
    return frame(Msg::CursorPos, w.bytes);
}

inline std::vector<uint8_t> makeAuthProof(const std::vector<uint8_t>& nonce, const std::vector<uint8_t>& mac) {
    Writer w;
    w.bytes.insert(w.bytes.end(), nonce.begin(), nonce.end());
    w.bytes.insert(w.bytes.end(), mac.begin(), mac.end());
    return frame(Msg::AuthProof, w.bytes);
}

enum : uint8_t { AuthWantsPairing = 1 << 0 };  // флаги AuthHello: iPad ждёт привязки по коду

inline std::vector<uint8_t> makePairRequest(const std::vector<uint8_t>& publicKey, const std::string& pcName) {
    Writer w;
    w.bytes.insert(w.bytes.end(), publicKey.begin(), publicKey.end());
    w.str(pcName);
    return frame(Msg::PairRequest, w.bytes);
}

inline std::vector<uint8_t> makePairNonce(const std::vector<uint8_t>& nonce) {
    return frame(Msg::PairNonce, nonce);
}

inline std::vector<uint8_t> makePairCancel(const std::string& reason) {
    Writer w;
    w.str(reason);
    return frame(Msg::PairCancel, w.bytes);
}

inline std::vector<uint8_t> makeAppInfo(const std::string& exeName) {
    Writer w;
    w.str(exeName);
    return frame(Msg::AppInfo, w.bytes);
}

// code: 0 — всё в порядке, 1 — ошибка, 2 — идёт подготовка (текст показывается на iPad).
inline std::vector<uint8_t> makeVideoStatus(uint8_t code, const std::string& message) {
    Writer w;
    w.u8(code);
    w.str(message);
    return frame(Msg::VideoStatus, w.bytes);
}

}  // namespace proto
