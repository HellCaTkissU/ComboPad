import Foundation

/// Действие кнопки: сочетание клавиш Windows. hold — клавиша держится, пока нажата кнопка
/// (короткий тап «залипает» до следующего тапа).
struct KeyAction: Codable, Hashable, Identifiable {
    var title: String
    var mods: UInt8
    var vk: UInt16
    var hold: Bool = false

    var id: String { "\(title)|\(mods)|\(vk)|\(hold ? 1 : 0)" }
    var combo: KeyCombo { KeyCombo(mods: KeyMods(rawValue: mods), vk: vk) }

    static func key(_ title: String, _ mods: KeyMods, _ vk: UInt16, hold: Bool = false) -> KeyAction {
        KeyAction(title: title, mods: mods.rawValue, vk: vk, hold: hold)
    }
}

extension KeyAction {
    /// Название на экране: у готовых кнопок — на языке интерфейса, свои — как написаны.
    var label: String { L10n.builtIn(title) }
}

/// Готовые действия, из которых собираются панель и радиальное меню.
enum ActionCatalog {
    // Модификаторы и пробел — «держать».
    static let ctrl = KeyAction.key("Ctrl", [], 0x11, hold: true)
    static let shift = KeyAction.key("Shift", [], 0x10, hold: true)
    static let alt = KeyAction.key("Alt", [], 0x12, hold: true)
    static let space = KeyAction.key("Пробел", [], 0x20, hold: true)

    static let undo = KeyAction.key("Отмена", .ctrl, 0x5A)
    static let redoShiftZ = KeyAction.key("Повтор", [.ctrl, .shift], 0x5A)
    static let redoY = KeyAction.key("Повтор", .ctrl, 0x59)
    static let brushSmaller = KeyAction.key("Кисть −", [], 0xDB)  // [
    static let brushBigger = KeyAction.key("Кисть +", [], 0xDD)   // ]
    static let copy = KeyAction.key("Копир.", .ctrl, 0x43)
    static let paste = KeyAction.key("Вставить", .ctrl, 0x56)
    static let cut = KeyAction.key("Вырезать", .ctrl, 0x58)
    static let save = KeyAction.key("Сохранить", .ctrl, 0x53)
    static let selectAll = KeyAction.key("Выдел. всё", .ctrl, 0x41)
    static let deselect = KeyAction.key("Снять выдел.", .ctrl, 0x44)
    static let esc = KeyAction.key("Esc", [], 0x1B)
    static let enter = KeyAction.key("Enter", [], 0x0D)
    static let delete = KeyAction.key("Delete", [], 0x2E)
    static let tab = KeyAction.key("Tab", [], 0x09)
    static let zoomIn = KeyAction.key("Масштаб +", .ctrl, 0xBB)
    static let zoomOut = KeyAction.key("Масштаб −", .ctrl, 0xBD)
    static let fitScreen = KeyAction.key("По экрану", .ctrl, 0x30)

    /// Всё, что можно добавить на панель или в меню.
    static let all: [KeyAction] = [
        ctrl, shift, alt, space, undo, redoShiftZ, redoY, brushSmaller, brushBigger,
        KeyAction.key("Кисть (B)", [], 0x42), KeyAction.key("Ластик (E)", [], 0x45),
        KeyAction.key("Пипетка (I)", [], 0x49), KeyAction.key("Перо (P)", [], 0x50),
        KeyAction.key("Лассо (L)", [], 0x4C), KeyAction.key("Выделение (M)", [], 0x4D),
        KeyAction.key("Перемещение (V)", [], 0x56), KeyAction.key("Заливка (G)", [], 0x47),
        KeyAction.key("Рука (H)", [], 0x48), KeyAction.key("Поворот (R)", [], 0x52),
        KeyAction.key("Трансформ.", .ctrl, 0x54), KeyAction.key("Новый слой", [.ctrl, .shift], 0x4E),
        zoomIn, zoomOut, fitScreen, copy, paste, cut, save, selectAll, deselect, esc, enter, delete, tab,
    ]
}

/// Набор кнопок для одной программы. Выбирается автоматически по активному окну на ПК.
struct Profile: Codable, Identifiable, Equatable {
    var id: String
    var name: String
    var exeNames: [String]  // имена .exe в нижнем регистре
    var panel: [KeyAction]
    var radial: [KeyAction]
    var undo: KeyAction
    var redo: KeyAction

    /// Название на экране («Остальные программы» — на языке интерфейса).
    var displayName: String { L10n.builtIn(name) }
}

enum DefaultProfiles {
    static let all: [Profile] = [photoshop, krita, clipStudio, generic]

    static let photoshop = Profile(
        id: "photoshop", name: "Photoshop", exeNames: ["photoshop.exe"],
        panel: [ActionCatalog.ctrl, ActionCatalog.alt, ActionCatalog.shift, ActionCatalog.space,
                ActionCatalog.undo, ActionCatalog.redoShiftZ, ActionCatalog.brushSmaller, ActionCatalog.brushBigger,
                KeyAction.key("Кисть", [], 0x42), KeyAction.key("Ластик", [], 0x45)],
        radial: [KeyAction.key("Кисть", [], 0x42), KeyAction.key("Ластик", [], 0x45),
                 KeyAction.key("Пипетка", [], 0x49), KeyAction.key("Лассо", [], 0x4C),
                 KeyAction.key("Перемещение", [], 0x56), KeyAction.key("Поворот вида", [], 0x52),
                 ActionCatalog.undo, ActionCatalog.redoShiftZ],
        undo: ActionCatalog.undo, redo: ActionCatalog.redoShiftZ)

    static let krita = Profile(
        id: "krita", name: "Krita", exeNames: ["krita.exe"],
        panel: [ActionCatalog.ctrl, ActionCatalog.alt, ActionCatalog.shift, ActionCatalog.space,
                ActionCatalog.undo, ActionCatalog.redoShiftZ, ActionCatalog.brushSmaller, ActionCatalog.brushBigger,
                KeyAction.key("Кисть", [], 0x42), KeyAction.key("Ластик", [], 0x45)],
        radial: [KeyAction.key("Кисть", [], 0x42), KeyAction.key("Ластик", [], 0x45),
                 KeyAction.key("Пипетка", [], 0x50), KeyAction.key("Выделение", .ctrl, 0x52),
                 KeyAction.key("Перемещение", [], 0x54), KeyAction.key("Зеркало вида", [], 0x4D),
                 ActionCatalog.undo, ActionCatalog.redoShiftZ],
        undo: ActionCatalog.undo, redo: ActionCatalog.redoShiftZ)

    static let clipStudio = Profile(
        id: "clipstudio", name: "Clip Studio Paint", exeNames: ["clipstudiopaint.exe"],
        panel: [ActionCatalog.ctrl, ActionCatalog.alt, ActionCatalog.shift, ActionCatalog.space,
                ActionCatalog.undo, ActionCatalog.redoY, ActionCatalog.brushSmaller, ActionCatalog.brushBigger,
                KeyAction.key("Перо", [], 0x50), KeyAction.key("Ластик", [], 0x45)],
        radial: [KeyAction.key("Перо", [], 0x50), KeyAction.key("Кисть", [], 0x42),
                 KeyAction.key("Ластик", [], 0x45), KeyAction.key("Пипетка", [], 0x49),
                 KeyAction.key("Выделение", [], 0x4D), KeyAction.key("Заливка", [], 0x47),
                 ActionCatalog.undo, ActionCatalog.redoY],
        undo: ActionCatalog.undo, redo: ActionCatalog.redoY)

    static let generic = Profile(
        id: "generic", name: "Остальные программы", exeNames: [],
        panel: [ActionCatalog.ctrl, ActionCatalog.alt, ActionCatalog.shift, ActionCatalog.space,
                ActionCatalog.undo, ActionCatalog.redoY, ActionCatalog.copy, ActionCatalog.paste,
                ActionCatalog.esc, ActionCatalog.enter],
        radial: [ActionCatalog.undo, ActionCatalog.redoY, ActionCatalog.copy, ActionCatalog.paste,
                 ActionCatalog.cut, ActionCatalog.save, ActionCatalog.esc, ActionCatalog.enter],
        undo: ActionCatalog.undo, redo: ActionCatalog.redoY)
}

/// Профили кнопок (сохраняются между запусками) и активная программа на ПК.
final class ProfileStore: ObservableObject {
    static let shared = ProfileStore()

    private static let storageKey = "profiles.v1"

    @Published var profiles: [Profile] {
        didSet { save() }
    }

    /// Программа активного окна на ПК («photoshop.exe»).
    @Published private(set) var activeExe: String = ""

    private init() {
        var loaded: [Profile] = []
        if let data = UserDefaults.standard.data(forKey: ProfileStore.storageKey),
           let decoded = try? JSONDecoder().decode([Profile].self, from: data) {
            loaded = decoded
        }
        // Профили, которых ещё нет (появились в новой версии), добавляем.
        for p in DefaultProfiles.all where !loaded.contains(where: { $0.id == p.id }) {
            loaded.append(p)
        }
        profiles = loaded
    }

    /// Профиль для текущей программы на ПК.
    var active: Profile {
        if !activeExe.isEmpty, let p = profiles.first(where: { $0.exeNames.contains(activeExe) }) {
            return p
        }
        return profiles.first(where: { $0.id == "generic" }) ?? DefaultProfiles.generic
    }

    func setActiveExe(_ exe: String) {
        let e = exe.lowercased()
        if e != activeExe { activeExe = e }
    }

    func reset(_ id: String) {
        guard let def = DefaultProfiles.all.first(where: { $0.id == id }),
              let i = profiles.firstIndex(where: { $0.id == id }) else { return }
        profiles[i] = def
    }

    func update(_ profile: Profile) {
        guard let i = profiles.firstIndex(where: { $0.id == profile.id }) else { return }
        profiles[i] = profile
    }

    private func save() {
        if let data = try? JSONEncoder().encode(profiles) {
            UserDefaults.standard.set(data, forKey: ProfileStore.storageKey)
        }
    }
}
