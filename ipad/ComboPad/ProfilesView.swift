import SwiftUI

/// Список профилей кнопок.
struct ProfilesView: View {
    @EnvironmentObject private var store: ProfileStore

    var body: some View {
        List {
            Section {
                LabeledContent("Программа на ПК", value: store.activeExe.isEmpty ? "—" : store.activeExe)
                LabeledContent("Профиль сейчас", value: store.active.name)
            } footer: {
                Text("Профиль выбирается сам — по активному окну на ПК.")
            }
            Section {
                ForEach(store.profiles) { p in
                    NavigationLink {
                        ProfileEditor(profileId: p.id)
                    } label: {
                        VStack(alignment: .leading, spacing: 2) {
                            Text(p.name)
                            if !p.exeNames.isEmpty {
                                Text(p.exeNames.joined(separator: ", "))
                                    .font(.footnote)
                                    .foregroundStyle(.secondary)
                            }
                        }
                    }
                }
            } header: {
                Text("Профили")
            }
        }
        .navigationTitle("Профили кнопок")
    }
}

/// Редактор профиля: кнопки панели и пункты радиального меню.
struct ProfileEditor: View {
    @EnvironmentObject private var store: ProfileStore
    let profileId: String
    @State private var adding: Slot?

    enum Slot: String, Identifiable {
        case panel
        case radial
        var id: String { rawValue }
    }

    private var profile: Profile {
        store.profiles.first(where: { $0.id == profileId }) ?? DefaultProfiles.generic
    }

    var body: some View {
        List {
            Section {
                ForEach(Array(profile.panel.enumerated()), id: \.offset) { item in
                    ActionRow(action: item.element)
                }
                .onDelete { offsets in edit { $0.panel.remove(atOffsets: offsets) } }
                .onMove { from, to in edit { $0.panel.move(fromOffsets: from, toOffset: to) } }
                Button {
                    adding = .panel
                } label: {
                    Label("Добавить кнопку", systemImage: "plus")
                }
            } header: {
                Text("Боковая панель")
            } footer: {
                Text("Кнопки «держать» (Ctrl, Shift, Alt, Пробел) нажаты, пока палец на кнопке. Короткий тап — «залипание» до следующего тапа.")
            }

            Section {
                ForEach(Array(profile.radial.enumerated()), id: \.offset) { item in
                    ActionRow(action: item.element)
                }
                .onDelete { offsets in edit { $0.radial.remove(atOffsets: offsets) } }
                .onMove { from, to in edit { $0.radial.move(fromOffsets: from, toOffset: to) } }
                if profile.radial.count < 8 {
                    Button {
                        adding = .radial
                    } label: {
                        Label("Добавить пункт", systemImage: "plus")
                    }
                }
            } header: {
                Text("Радиальное меню (до 8 пунктов)")
            } footer: {
                Text("Открывается сжатием Apple Pencil Pro. Наведи ручку на пункт и отпусти — или коснись пункта.")
            }

            Section {
                LabeledContent("Отмена", value: KeyNames.describe(profile.undo))
                LabeledContent("Повтор", value: KeyNames.describe(profile.redo))
            } footer: {
                Text("Срабатывают на тап двумя и тремя пальцами и на действия Pencil «Отмена» и «Повтор».")
            }

            Section {
                Button("Вернуть как было", role: .destructive) {
                    store.reset(profileId)
                }
            }
        }
        .toolbar { EditButton() }
        .navigationTitle(profile.name)
        .sheet(item: $adding) { slot in
            ActionPicker { action in
                edit { p in
                    if slot == .panel {
                        p.panel.append(action)
                    } else if p.radial.count < 8 {
                        p.radial.append(action)
                    }
                }
                adding = nil
            }
        }
    }

    private func edit(_ change: (inout Profile) -> Void) {
        var p = profile
        change(&p)
        store.update(p)
    }
}

/// Выбор действия: готовое или своё сочетание.
struct ActionPicker: View {
    let onPick: (KeyAction) -> Void
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            List {
                Section {
                    NavigationLink {
                        CustomActionEditor(onDone: onPick)
                    } label: {
                        Label("Своё сочетание…", systemImage: "keyboard")
                    }
                }
                Section {
                    ForEach(Array(ActionCatalog.all.enumerated()), id: \.offset) { item in
                        Button {
                            onPick(item.element)
                        } label: {
                            ActionRow(action: item.element)
                        }
                        .foregroundStyle(Color.primary)
                    }
                } header: {
                    Text("Готовые")
                }
            }
            .navigationTitle("Добавить")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .cancellationAction) {
                    Button("Отмена") { dismiss() }
                }
            }
        }
    }
}

/// Своё сочетание клавиш.
struct CustomActionEditor: View {
    let onDone: (KeyAction) -> Void
    @State private var title = ""
    @State private var ctrl = false
    @State private var shift = false
    @State private var alt = false
    @State private var win = false
    @State private var key = KeyChoice.all[0]
    @State private var hold = false

    var body: some View {
        Form {
            Section {
                TextField("Название на кнопке", text: $title)
            }
            Section {
                Toggle("Ctrl", isOn: $ctrl)
                Toggle("Shift", isOn: $shift)
                Toggle("Alt", isOn: $alt)
                Toggle("Win", isOn: $win)
                Picker("Клавиша", selection: $key) {
                    ForEach(KeyChoice.all) { k in
                        Text(k.name).tag(k)
                    }
                }
                Toggle("Держать, пока нажата кнопка", isOn: $hold)
            } footer: {
                Text("Получится: \(KeyNames.describe(makeAction()))")
            }
            Section {
                Button("Добавить") {
                    onDone(makeAction())
                }
            }
        }
        .navigationTitle("Своё сочетание")
    }

    private func makeAction() -> KeyAction {
        var mods: KeyMods = []
        if ctrl { mods.insert(.ctrl) }
        if shift { mods.insert(.shift) }
        if alt { mods.insert(.alt) }
        if win { mods.insert(.win) }
        let name = title.trimmingCharacters(in: .whitespaces)
        let action = KeyAction(title: "", mods: mods.rawValue, vk: key.vk, hold: hold)
        var result = action
        result.title = name.isEmpty ? KeyNames.combo(action) : name
        return result
    }
}

struct ActionRow: View {
    let action: KeyAction

    var body: some View {
        HStack {
            Text(action.title)
            Spacer()
            Text(KeyNames.describe(action))
                .font(.footnote.monospaced())
                .foregroundStyle(.secondary)
        }
    }
}

/// Клавиша для своего сочетания.
struct KeyChoice: Hashable, Identifiable {
    let name: String
    let vk: UInt16
    var id: UInt16 { vk }

    static let all: [KeyChoice] = {
        var list: [KeyChoice] = []
        for code in UInt16(0x41)...UInt16(0x5A) {
            list.append(KeyChoice(name: String(Character(Unicode.Scalar(UInt8(code)))), vk: code))
        }
        for code in UInt16(0x30)...UInt16(0x39) {
            list.append(KeyChoice(name: String(Character(Unicode.Scalar(UInt8(code)))), vk: code))
        }
        for i in 1...12 {
            list.append(KeyChoice(name: "F\(i)", vk: UInt16(0x6F + i)))
        }
        list += [
            KeyChoice(name: "[", vk: 0xDB), KeyChoice(name: "]", vk: 0xDD),
            KeyChoice(name: "+", vk: 0xBB), KeyChoice(name: "−", vk: 0xBD),
            KeyChoice(name: "Пробел", vk: 0x20), KeyChoice(name: "Enter", vk: 0x0D),
            KeyChoice(name: "Esc", vk: 0x1B), KeyChoice(name: "Tab", vk: 0x09),
            KeyChoice(name: "Delete", vk: 0x2E), KeyChoice(name: "Backspace", vk: 0x08),
            KeyChoice(name: "←", vk: 0x25), KeyChoice(name: "↑", vk: 0x26),
            KeyChoice(name: "→", vk: 0x27), KeyChoice(name: "↓", vk: 0x28),
            KeyChoice(name: "Ctrl", vk: 0x11), KeyChoice(name: "Shift", vk: 0x10), KeyChoice(name: "Alt", vk: 0x12),
        ]
        return list
    }()
}

/// Человеческие названия сочетаний: «Ctrl+Shift+Z».
enum KeyNames {
    static func key(_ vk: UInt16) -> String {
        KeyChoice.all.first(where: { $0.vk == vk })?.name ?? ("0x" + String(vk, radix: 16, uppercase: true))
    }

    static func combo(_ a: KeyAction) -> String {
        let m = KeyMods(rawValue: a.mods)
        var parts: [String] = []
        if m.contains(.ctrl) { parts.append("Ctrl") }
        if m.contains(.shift) { parts.append("Shift") }
        if m.contains(.alt) { parts.append("Alt") }
        if m.contains(.win) { parts.append("Win") }
        parts.append(key(a.vk))
        return parts.joined(separator: "+")
    }

    static func describe(_ a: KeyAction) -> String {
        combo(a) + (a.hold ? " · держать" : "")
    }
}
