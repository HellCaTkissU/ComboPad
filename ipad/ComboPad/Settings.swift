import Foundation
import UIKit

/// Что делать по двойному тапу или сжатию Apple Pencil Pro.
enum PencilAction: String, CaseIterable, Identifiable {
    case none
    case radialMenu
    case toggleEraser
    case undo
    case redo
    case holdBarrel
    case holdSpace
    case holdAlt

    var id: String { rawValue }

    var title: String {
        switch self {
        case .none: return "Ничего"
        case .radialMenu: return "Радиальное меню"
        case .toggleEraser: return "Ластик ↔ кисть"
        case .undo: return "Отмена"
        case .redo: return "Повтор"
        case .holdBarrel: return "Кнопка пера, пока сжато"
        case .holdSpace: return "Пробел (сдвиг холста), пока сжато"
        case .holdAlt: return "Alt (пипетка), пока сжато"
        }
    }

    /// Действие «пока держишь»: начинается при сжатии, заканчивается при отпускании.
    var isHold: Bool {
        self == .holdBarrel || self == .holdSpace || self == .holdAlt
    }

    /// Для двойного тапа «пока держишь» не имеет смысла.
    static var tapChoices: [PencilAction] { [.none, .toggleEraser, .radialMenu, .undo, .redo] }
}

/// Что делают пальцы.
enum FingerMode: String, CaseIterable, Identifiable {
    case gestures  // тапы — отмена/повтор; два пальца — сдвиг/масштаб/поворот холста средствами программы
    case touch     // пальцы — сенсорный экран Windows
    case off

    var id: String { rawValue }

    var title: String {
        switch self {
        case .gestures: return "Жесты"
        case .touch: return "Касания"
        case .off: return "Выключены"
        }
    }

    var details: String {
        switch self {
        case .gestures:
            return "Один палец не делает ничего (можно класть ладонь). Тап двумя пальцами — отмена, тремя — повтор. Двумя пальцами двигаешь, масштабируешь и поворачиваешь холст — как на сенсорном экране."
        case .touch:
            return "Пальцы работают как сенсорный экран Windows: тап — клик, перетаскивание, прокрутка, жесты."
        case .off:
            return "Пальцы ничего не делают — работает только Pencil."
        }
    }
}

/// Где боковая панель кнопок.
enum PanelSide: String, CaseIterable, Identifiable {
    case left
    case right
    case hidden

    var id: String { rawValue }

    var title: String {
        switch self {
        case .left: return "Слева"
        case .right: return "Справа"
        case .hidden: return "Скрыта"
        }
    }
}

enum RedoStyle: String, CaseIterable, Identifiable {
    case ctrlShiftZ
    case ctrlY

    var id: String { rawValue }

    var title: String {
        switch self {
        case .ctrlShiftZ: return "Ctrl+Shift+Z (Photoshop, Krita)"
        case .ctrlY: return "Ctrl+Y (Clip Studio Paint)"
        }
    }

    var combo: KeyCombo {
        switch self {
        case .ctrlShiftZ: return KeyCombo(mods: [.ctrl, .shift], vk: VK.z)
        case .ctrlY: return KeyCombo(mods: .ctrl, vk: VK.y)
        }
    }
}

/// Режим работы.
enum WorkMode: String, CaseIterable, Identifiable {
    case tablet   // как Wacom: видео нет, смотришь на монитор ПК
    case mirror   // экран ПК на iPad, рисуешь прямо по картинке
    case monitor  // iPad — отдельный второй монитор Windows

    var id: String { rawValue }

    var title: String {
        switch self {
        case .tablet: return "Планшет"
        case .mirror: return "Зеркало"
        case .monitor: return "Монитор"
        }
    }

    var subtitle: String {
        switch self {
        case .tablet: return "Перо управляет монитором ПК, на iPad картинки нет — минимальная задержка"
        case .mirror: return "Экран выбранного монитора ПК показывается на iPad, рисуешь прямо по нему"
        case .monitor: return "iPad — второй экран Windows: переносишь на него окна и рисуешь прямо по ним"
        }
    }

    var icon: String {
        switch self {
        case .tablet: return "scribble"
        case .mirror: return "display"
        case .monitor: return "display.2"
        }
    }

    var hasVideo: Bool { self != .tablet }
}

/// Где второй монитор стоит относительно остальных мониторов ПК.
enum MonitorPosition: Int, CaseIterable, Identifiable {
    case right = 0
    case left = 1
    case top = 2
    case bottom = 3

    var id: Int { rawValue }

    var title: String {
        switch self {
        case .right: return "Справа"
        case .left: return "Слева"
        case .top: return "Сверху"
        case .bottom: return "Снизу"
        }
    }
}

/// Качество видео в режиме «Зеркало».
enum VideoQuality: String, CaseIterable, Identifiable {
    case sharp
    case balanced
    case fast

    var id: String { rawValue }

    var title: String {
        switch self {
        case .sharp: return "Чётко"
        case .balanced: return "Баланс"
        case .fast: return "Быстро"
        }
    }

    var details: String {
        switch self {
        case .sharp: return "полное разрешение iPad, 40 Мбит/с"
        case .balanced: return "80% разрешения, 20 Мбит/с"
        case .fast: return "60% разрешения, 10 Мбит/с — для Wi-Fi и слабых ПК"
        }
    }

    /// Доля разрешения области iPad.
    var scale: Double {
        switch self {
        case .sharp: return 1.0
        case .balanced: return 0.8
        case .fast: return 0.6
        }
    }

    var bitrateKbps: Int {
        switch self {
        case .sharp: return 40_000
        case .balanced: return 20_000
        case .fast: return 10_000
        }
    }
}

/// Настройки приложения (сохраняются между запусками).
final class AppSettings: ObservableObject {
    static let shared = AppSettings()

    private let defaults = UserDefaults.standard

    @Published var mode: WorkMode {
        didSet { defaults.set(mode.rawValue, forKey: "mode") }
    }

    @Published var videoQuality: VideoQuality {
        didSet { defaults.set(videoQuality.rawValue, forKey: "videoQuality") }
    }

    @Published var videoFps: Int {
        didSet { defaults.set(videoFps, forKey: "videoFps") }
    }

    /// Масштаб интерфейса Windows на втором мониторе (0 — не менять).
    @Published var monitorScale: Int {
        didSet { defaults.set(monitorScale, forKey: "monitorScale") }
    }

    @Published var monitorPosition: MonitorPosition {
        didSet { defaults.set(monitorPosition.rawValue, forKey: "monitorPosition") }
    }

    @Published var fingerMode: FingerMode {
        didSet { defaults.set(fingerMode.rawValue, forKey: "fingerMode") }
    }

    @Published var panelSide: PanelSide {
        didSet { defaults.set(panelSide.rawValue, forKey: "panelSide") }
    }

    /// «Мгновенный штрих»: iPad сразу рисует временную линию под Pencil, пока видео догоняет.
    @Published var wetInk: Bool {
        didSet { defaults.set(wetInk, forKey: "wetInk") }
    }

    /// Показано ли знакомство с приложением.
    @Published var onboardingDone: Bool {
        didSet { defaults.set(onboardingDone, forKey: "onboardingDone") }
    }

    /// Кривая нажима: меньше 1 — мягче (толстая линия при лёгком нажиме), больше 1 — жёстче.
    @Published var pressureCurve: Double {
        didSet { defaults.set(pressureCurve, forKey: "pressureCurve") }
    }

    /// Доля максимальной силы Pencil, при которой нажим уже 100%.
    @Published var pressureFullAt: Double {
        didSet { defaults.set(pressureFullAt, forKey: "pressureFullAt") }
    }

    @Published var doubleTapAction: PencilAction {
        didSet { defaults.set(doubleTapAction.rawValue, forKey: "doubleTapAction") }
    }

    @Published var squeezeAction: PencilAction {
        didSet { defaults.set(squeezeAction.rawValue, forKey: "squeezeAction") }
    }

    @Published var redoStyle: RedoStyle {
        didSet { defaults.set(redoStyle.rawValue, forKey: "redoStyle") }
    }

    @Published var fingerGestures: Bool {
        didSet { defaults.set(fingerGestures, forKey: "fingerGestures") }
    }

    @Published var keepAspect: Bool {
        didSet { defaults.set(keepAspect, forKey: "keepAspect") }
    }

    @Published var showPenDot: Bool {
        didSet { defaults.set(showPenDot, forKey: "showPenDot") }
    }

    @Published var haptics: Bool {
        didSet { defaults.set(haptics, forKey: "haptics") }
    }

    @Published var allowWiFi: Bool {
        didSet { defaults.set(allowWiFi, forKey: "allowWiFi") }
    }

    private init() {
        let d = UserDefaults.standard
        mode = WorkMode(rawValue: d.string(forKey: "mode") ?? "") ?? .mirror
        videoQuality = VideoQuality(rawValue: d.string(forKey: "videoQuality") ?? "") ?? .balanced
        videoFps = d.object(forKey: "videoFps") as? Int ?? 60
        monitorScale = d.object(forKey: "monitorScale") as? Int ?? 200
        monitorPosition = MonitorPosition(rawValue: d.object(forKey: "monitorPosition") as? Int ?? 0) ?? .right
        fingerMode = FingerMode(rawValue: d.string(forKey: "fingerMode") ?? "") ?? .gestures
        panelSide = PanelSide(rawValue: d.string(forKey: "panelSide") ?? "") ?? .left
        wetInk = d.object(forKey: "wetInk") as? Bool ?? true
        onboardingDone = d.object(forKey: "onboardingDone") as? Bool ?? false
        pressureCurve = d.object(forKey: "pressureCurve") as? Double ?? 1.0
        pressureFullAt = d.object(forKey: "pressureFullAt") as? Double ?? 0.7
        doubleTapAction = PencilAction(rawValue: d.string(forKey: "doubleTapAction") ?? "") ?? .toggleEraser
        squeezeAction = PencilAction(rawValue: d.string(forKey: "squeezeAction") ?? "") ?? .radialMenu
        redoStyle = RedoStyle(rawValue: d.string(forKey: "redoStyle") ?? "") ?? .ctrlShiftZ
        fingerGestures = d.object(forKey: "fingerGestures") as? Bool ?? true
        keepAspect = d.object(forKey: "keepAspect") as? Bool ?? true
        showPenDot = d.object(forKey: "showPenDot") as? Bool ?? true
        haptics = d.object(forKey: "haptics") as? Bool ?? true
        allowWiFi = d.object(forKey: "allowWiFi") as? Bool ?? true
    }

    func resetPressure() {
        pressureCurve = 1.0
        pressureFullAt = 0.7
    }

    /// Сила касания Pencil -> нажим 0..1 с учётом настроек.
    func pressure(force: CGFloat, maxForce: CGFloat) -> Float {
        let maxF = maxForce > 0 ? Double(maxForce) : 4.0
        let full = max(0.1, pressureFullAt) * maxF
        let raw = min(max(Double(force) / full, 0), 1)
        let curved = pow(raw, pressureCurve)
        return Float(max(curved, 0.001))  // в касании нажим не бывает нулевым
    }
}

/// Состояние пера, которое видно в интерфейсе (ластик, всплывающие подсказки).
final class PenState: ObservableObject {
    static let shared = PenState()

    @Published var eraser = false
    @Published private(set) var toast: String?
    /// Верхняя панель. В режиме «Монитор» она прячется, чтобы экран был целиком под Windows.
    @Published var barVisible = true

    private var toastToken = UUID()

    private init() {}

    func flash(_ text: String) {
        let token = UUID()
        toastToken = token
        toast = text
        DispatchQueue.main.asyncAfter(deadline: .now() + 0.9) { [weak self] in
            guard let self = self, self.toastToken == token else { return }
            self.toast = nil
        }
    }
}

enum NetInfo {
    /// IPv4-адрес iPad в сети Wi-Fi (интерфейс en0) или nil.
    static func wifiAddress() -> String? {
        var head: UnsafeMutablePointer<ifaddrs>?
        guard getifaddrs(&head) == 0, let first = head else { return nil }
        defer { freeifaddrs(head) }

        var result: String?
        var cursor: UnsafeMutablePointer<ifaddrs>? = first
        while let ifa = cursor {
            cursor = ifa.pointee.ifa_next
            guard let addr = ifa.pointee.ifa_addr, addr.pointee.sa_family == UInt8(AF_INET) else { continue }
            guard String(cString: ifa.pointee.ifa_name) == "en0" else { continue }
            var host = [CChar](repeating: 0, count: Int(NI_MAXHOST))
            let rc = getnameinfo(addr, socklen_t(addr.pointee.sa_len), &host, socklen_t(host.count),
                                 nil, 0, NI_NUMERICHOST)
            if rc == 0 {
                result = host.withUnsafeBufferPointer { String(cString: $0.baseAddress!) }
            }
        }
        return result
    }
}
