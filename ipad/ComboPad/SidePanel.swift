import SwiftUI

/// Боковая панель кнопок. Набор кнопок — из профиля активной программы на ПК.
struct SidePanel: View {
    @EnvironmentObject private var profiles: ProfileStore

    var body: some View {
        let profile = profiles.active
        VStack(spacing: 8) {
            Text(profile.displayName)
                .font(.system(size: 11, weight: .semibold))
                .foregroundStyle(Brand.muted)
                .lineLimit(2)
                .multilineTextAlignment(.center)
                .frame(width: 72)
            ForEach(Array(profile.panel.enumerated()), id: \.offset) { item in
                PanelButton(action: item.element)
            }
        }
        .padding(.vertical, 10)
        .padding(.horizontal, 6)
        .background(Brand.card.opacity(0.94), in: RoundedRectangle(cornerRadius: 18, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 18, style: .continuous).strokeBorder(Brand.line, lineWidth: 1))
        .id(profile.id)  // смена профиля пересоздаёт кнопки (и отпускает «залипшие»)
    }
}

/// Кнопка панели. Для «держать»-кнопок (Ctrl, Shift, Alt, Пробел): клавиша нажата, пока палец на кнопке;
/// короткий тап — «залипание» до следующего тапа (кнопка подсвечивается оранжевым).
struct PanelButton: View {
    let action: KeyAction
    @State private var pressed = false
    @State private var latched = false
    @State private var pressStart = Date()

    var body: some View {
        Text(action.label)
            .font(.system(size: 13, weight: .semibold))
            .foregroundStyle(foreground)
            .lineLimit(2)
            .minimumScaleFactor(0.7)
            .multilineTextAlignment(.center)
            .frame(width: 72, height: 44)
            .background(background, in: RoundedRectangle(cornerRadius: 10, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: 10, style: .continuous)
                .strokeBorder(latched || pressed ? Color.clear : Brand.line, lineWidth: 1))
            .contentShape(Rectangle())
            .gesture(
                DragGesture(minimumDistance: 0)
                    .onChanged { _ in
                        guard !pressed else { return }
                        pressed = true
                        pressStart = Date()
                        if action.hold && !latched {
                            PCLink.shared.sendAction(.down, action.combo)
                        }
                    }
                    .onEnded { _ in
                        pressed = false
                        if action.hold {
                            let quick = Date().timeIntervalSince(pressStart) < 0.25
                            if latched {
                                latched = false
                                PCLink.shared.sendAction(.up, action.combo)
                            } else if quick {
                                latched = true
                            } else {
                                PCLink.shared.sendAction(.up, action.combo)
                            }
                        } else {
                            PCLink.shared.sendAction(.tap, action.combo)
                        }
                    }
            )
            .onDisappear {
                if latched || (pressed && action.hold) {
                    PCLink.shared.sendAction(.up, action.combo)
                }
            }
    }

    private var background: Color {
        if latched { return Brand.warn }
        if pressed { return Brand.accent }
        return Color.white.opacity(0.06)
    }

    private var foreground: Color {
        latched || pressed ? Brand.accentInk : Brand.text
    }
}
