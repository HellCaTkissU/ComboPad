import Foundation

/// Протокол ComboPad (описание — в PROTOCOL.md). Все числа — little-endian.
/// Сообщение: [тип: 1 байт][флаги: 1 байт][длина данных: 4 байта][данные].
enum Proto {
    static let version: UInt16 = 2
    static let port: UInt16 = 47800
    static let headerSize = 6
    static let maxPayload = 16 << 20  // ПК -> iPad: опорный кадр видео может быть большим
}

enum MsgType: UInt8 {
    case hello = 0x01
    case displayConfig = 0x02
    case videoControl = 0x03
    case keyframeRequest = 0x04
    case displayRequest = 0x05
    case pairInfo = 0x06
    case authHello = 0x07
    case authProof = 0x08
    case authOk = 0x09
    case pairRequest = 0x0A
    case pairCommit = 0x0B
    case pairNonce = 0x0C
    case pairReveal = 0x0D
    case pairSecret = 0x0E
    case pairCancel = 0x0F
    case pen = 0x10
    case touch = 0x11
    case action = 0x20
    case ping = 0x30
    case pong = 0x31
    case videoFormat = 0x40
    case videoFrame = 0x41
    case cursorShape = 0x42
    case cursorPos = 0x43
    case videoStatus = 0x44
    case appInfo = 0x46
}

enum TouchPhase: UInt8 {
    case down = 1
    case move = 2
    case up = 3
    case cancel = 4
}

/// Одно касание пальца для Windows (координаты 0..1 в рабочей области).
struct TouchContact {
    var id: UInt32
    var phase: TouchPhase
    var x: Float
    var y: Float
}

enum PenPhase: UInt8 {
    case hover = 0
    case down = 1
    case move = 2
    case up = 3
    case cancel = 4
    case hoverExit = 5
}

struct PenButtons: OptionSet {
    let rawValue: UInt8
    static let eraser = PenButtons(rawValue: 1 << 0)
    static let barrel = PenButtons(rawValue: 1 << 1)
}

struct PenSample {
    var phase: PenPhase
    var buttons: PenButtons
    var x: Float
    var y: Float
    var pressure: Float
    var altitude: Float
    var azimuth: Float
    var roll: Float
    var hoverZ: Float
}

struct KeyMods: OptionSet {
    let rawValue: UInt8
    static let ctrl = KeyMods(rawValue: 1 << 0)
    static let shift = KeyMods(rawValue: 1 << 1)
    static let alt = KeyMods(rawValue: 1 << 2)
    static let win = KeyMods(rawValue: 1 << 3)
}

/// Виртуальные коды клавиш Windows.
enum VK {
    static let space: UInt16 = 0x20
    static let alt: UInt16 = 0x12
    static let y: UInt16 = 0x59
    static let z: UInt16 = 0x5A
}

struct KeyCombo: Equatable {
    var mods: KeyMods
    var vk: UInt16
}

enum ActionKind: UInt8 {
    case tap = 0
    case down = 1
    case up = 2
}

/// Монотонные часы в микросекундах (для пинга и меток времени).
enum MonoClock {
    static func micros() -> UInt64 { DispatchTime.now().uptimeNanoseconds / 1000 }
}

// MARK: - Запись и чтение байтов

struct ByteWriter {
    private(set) var bytes: [UInt8] = []

    mutating func u8(_ v: UInt8) { bytes.append(v) }
    mutating func u16(_ v: UInt16) { put(UInt64(v), count: 2) }
    mutating func u32(_ v: UInt32) { put(UInt64(v), count: 4) }
    mutating func u64(_ v: UInt64) { put(v, count: 8) }
    mutating func f32(_ v: Float) { u32(v.bitPattern) }

    mutating func str(_ s: String) {
        let b = Array(s.utf8.prefix(1000))
        u16(UInt16(b.count))
        bytes.append(contentsOf: b)
    }

    private mutating func put(_ v: UInt64, count: Int) {
        for i in 0..<count {
            bytes.append(UInt8(truncatingIfNeeded: v >> UInt64(8 * i)))
        }
    }
}

struct ByteReader {
    struct Underflow: Error {}

    private let bytes: [UInt8]
    private var pos = 0

    init(_ bytes: [UInt8]) {
        self.bytes = bytes
    }

    mutating func u8() throws -> UInt8 {
        let v = try take(1)
        return UInt8(truncatingIfNeeded: v)
    }

    mutating func u16() throws -> UInt16 {
        let v = try take(2)
        return UInt16(truncatingIfNeeded: v)
    }

    mutating func u32() throws -> UInt32 {
        let v = try take(4)
        return UInt32(truncatingIfNeeded: v)
    }

    mutating func u64() throws -> UInt64 {
        return try take(8)
    }

    mutating func f32() throws -> Float {
        let v = try u32()
        return Float(bitPattern: v)
    }

    /// Всё, что осталось до конца данных.
    mutating func rest() -> ArraySlice<UInt8> {
        let r = bytes[pos...]
        pos = bytes.count
        return r
    }

    mutating func str() throws -> String {
        let len = try u16()
        let n = Int(len)
        guard pos + n <= bytes.count else { throw Underflow() }
        let s = String(decoding: bytes[pos..<(pos + n)], as: UTF8.self)
        pos += n
        return s
    }

    private mutating func take(_ n: Int) throws -> UInt64 {
        guard pos + n <= bytes.count else { throw Underflow() }
        var v: UInt64 = 0
        for i in 0..<n {
            v |= UInt64(bytes[pos + i]) << UInt64(8 * i)
        }
        pos += n
        return v
    }
}

// MARK: - Кадры

struct Frame {
    let type: UInt8
    let flags: UInt8  // бит 0 — данные зашифрованы (Wi-Fi)
    let payload: [UInt8]
}

struct FrameParser {
    struct BadFrame: Error {}

    private var buffer: [UInt8] = []

    mutating func append(_ data: Data) {
        buffer.append(contentsOf: data)
    }

    /// Следующий целый кадр или nil, если данных пока не хватает.
    mutating func next() throws -> Frame? {
        guard buffer.count >= Proto.headerSize else { return nil }
        var len = 0
        for i in 0..<4 {
            len |= Int(buffer[2 + i]) << (8 * i)
        }
        guard len <= Proto.maxPayload else { throw BadFrame() }
        let total = Proto.headerSize + len
        guard buffer.count >= total else { return nil }
        let frame = Frame(type: buffer[0], flags: buffer[1], payload: Array(buffer[Proto.headerSize..<total]))
        buffer.removeFirst(total)
        return frame
    }
}

enum Msg {
    static func frame(_ type: MsgType, _ payload: [UInt8]) -> Data {
        var w = ByteWriter()
        w.u8(type.rawValue)
        w.u8(0)
        w.u32(UInt32(payload.count))
        return Data(w.bytes + payload)
    }

    static func hello(name: String) -> Data {
        var w = ByteWriter()
        w.u16(Proto.version)
        w.str(name)
        return frame(.hello, w.bytes)
    }

    static func pen(seq: UInt32, timeMicros: UInt64, _ s: PenSample) -> Data {
        var w = ByteWriter()
        w.u32(seq)
        w.u64(timeMicros)
        w.u8(s.phase.rawValue)
        w.u8(s.buttons.rawValue)
        w.f32(s.x)
        w.f32(s.y)
        w.f32(s.pressure)
        w.f32(s.altitude)
        w.f32(s.azimuth)
        w.f32(s.roll)
        w.f32(s.hoverZ)
        return frame(.pen, w.bytes)
    }

    static func action(_ kind: ActionKind, _ combo: KeyCombo) -> Data {
        var w = ByteWriter()
        w.u8(kind.rawValue)
        w.u8(combo.mods.rawValue)
        w.u16(combo.vk)
        return frame(.action, w.bytes)
    }

    static func ping(_ t: UInt64) -> Data {
        var w = ByteWriter()
        w.u64(t)
        return frame(.ping, w.bytes)
    }

    /// Включить/выключить видео. maxWidth/maxHeight — размер области на iPad в пикселях.
    static func videoControl(enabled: Bool, maxWidth: Int, maxHeight: Int, fps: Int, bitrateKbps: Int) -> Data {
        var w = ByteWriter()
        w.u8(enabled ? 1 : 0)
        w.u16(UInt16(clamping: maxWidth))
        w.u16(UInt16(clamping: maxHeight))
        w.u8(UInt8(clamping: fps))
        w.u32(UInt32(clamping: bitrateKbps))
        return frame(.videoControl, w.bytes)
    }

    /// Все активные касания пальцев одним сообщением (так требует Windows).
    static func touch(_ contacts: [TouchContact]) -> Data {
        var w = ByteWriter()
        let list = contacts.prefix(10)
        w.u8(UInt8(list.count))
        for c in list {
            w.u32(c.id)
            w.u8(c.phase.rawValue)
            w.f32(c.x)
            w.f32(c.y)
        }
        return frame(.touch, w.bytes)
    }

    static func keyframeRequest() -> Data {
        frame(.keyframeRequest, [])
    }

    /// Привязка для Wi-Fi (отправляется только по кабелю).
    static func pairInfo(secret: Data, deviceId: String, wifiAddress: String) -> Data {
        var w = ByteWriter()
        for b in secret { w.u8(b) }
        w.str(deviceId)
        w.str(wifiAddress)
        return frame(.pairInfo, w.bytes)
    }

    /// wantsPairing — iPad ждёт привязки по коду (пользователь нажал «Подключить ПК по Wi-Fi»).
    static func authHello(nonce: Data, deviceId: String, wantsPairing: Bool, name: String) -> Data {
        var w = ByteWriter()
        for b in nonce { w.u8(b) }
        w.str(deviceId)
        w.u8(wantsPairing ? 1 : 0)
        w.str(name)
        return frame(.authHello, w.bytes)
    }

    static func authOk(mac: Data) -> Data {
        frame(.authOk, [UInt8](mac))
    }

    /// Привязка по коду: открытый ключ iPad (65 байт) и обязательство (32 байта).
    static func pairCommit(publicKey: Data, commitment: Data) -> Data {
        frame(.pairCommit, [UInt8](publicKey) + [UInt8](commitment))
    }

    static func pairReveal(nonce: Data) -> Data {
        frame(.pairReveal, [UInt8](nonce))
    }

    static func pairSecret(_ sealed: [UInt8]) -> Data {
        frame(.pairSecret, sealed)
    }

    static func pairCancel(reason: String) -> Data {
        var w = ByteWriter()
        w.str(reason)
        return frame(.pairCancel, w.bytes)
    }

    /// Нужен ли виртуальный второй монитор на ПК и какой (размер — экран iPad в пикселях).
    static func displayRequest(enabled: Bool, width: Int, height: Int, hz: Int, scalePercent: Int,
                               position: Int) -> Data {
        var w = ByteWriter()
        w.u8(enabled ? 1 : 0)
        w.u16(UInt16(clamping: width))
        w.u16(UInt16(clamping: height))
        w.u8(UInt8(clamping: hz))
        w.u16(UInt16(clamping: scalePercent))
        w.u8(UInt8(clamping: position))
        return frame(.displayRequest, w.bytes)
    }
}
