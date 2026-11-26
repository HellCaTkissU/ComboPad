import Foundation
import SwiftUI

struct SettingsView: View {
    @EnvironmentObject private var settings: AppSettings
    @EnvironmentObject private var link: PCLink
    @EnvironmentObject private var profiles: ProfileStore
    @Environment(\.dismiss) private var dismiss

    var body: some View {
        NavigationStack {
            Form {
                Section {
                    HStack(spacing: 16) {
                        BrandLogo(size: 54)
                        VStack(alignment: .leading, spacing: 3) {
                            Text("ComboPad")
                                .font(.system(size: 20, weight: .bold))
                            HStack(spacing: 6) {
                                Circle()
                                    .fill(link.isConnected ? Brand.ok : Brand.warn)
                                    .frame(width: 8, height: 8)
                                Text(connectionLine)
                                    .font(.system(size: 14))
                                    .foregroundStyle(.secondary)
                            }
                        }
                        Spacer()
                        Text(appVersion)
                            .font(.system(size: 13, weight: .semibold).monospacedDigit())
                            .foregroundStyle(Brand.accent)
                            .padding(.horizontal, 10)
                            .padding(.vertical, 5)
                            .background(Brand.accent.opacity(0.12), in: Capsule())
                    }
                    .padding(.vertical, 6)
                }

                Section {
                    Picker("Режим", selection: $settings.mode) {
                        ForEach(WorkMode.allCases) { m in
                            Label(m.title, systemImage: m.icon).tag(m)
                        }
                    }
                    .pickerStyle(.segmented)
                    Text(settings.mode.subtitle)
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                } header: {
                    Text("Режим")
                }

                if settings.mode == .monitor {
                    Section {
                        Picker("Расположение", selection: $settings.monitorPosition) {
                            ForEach(MonitorPosition.allCases) { p in
                                Text(p.title).tag(p)
                            }
                        }
                        .pickerStyle(.segmented)
                        Picker("Масштаб интерфейса Windows", selection: $settings.monitorScale) {
                            Text("Не менять").tag(0)
                            ForEach([150, 175, 200, 225, 250], id: \.self) { v in
                                Text("\(v)%").tag(v)
                            }
                        }
                        if let t = link.target, link.videoInfo != nil {
                            LabeledContent("Монитор на ПК", value: "\(t.width)×\(t.height)")
                        }
                    } header: {
                        Text("Второй монитор")
                    } footer: {
                        Text("Монитор появляется в Windows, пока iPad подключён в этом режиме, и исчезает через 15 секунд после отключения. Разрешение — как у экрана iPad; повернёшь iPad — повернётся и монитор. Нужен драйвер Parsec VDD на ПК (окно ComboPad → «Второй монитор»).")
                    }
                }

                if settings.mode.hasVideo {
                    Section {
                        Picker("Качество", selection: $settings.videoQuality) {
                            ForEach(VideoQuality.allCases) { q in
                                Text(q.title).tag(q)
                            }
                        }
                        .pickerStyle(.segmented)
                        Text(settings.videoQuality.details)
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                        Picker("Частота кадров", selection: $settings.videoFps) {
                            Text("30 к/с").tag(30)
                            Text("60 к/с").tag(60)
                            Text("120 к/с").tag(120)
                        }
                        .pickerStyle(.segmented)
                        Toggle("Мгновенный штрих", isOn: $settings.wetInk)
                        if let v = link.videoInfo {
                            LabeledContent("Видео", value: "\(v.width)×\(v.height)")
                            LabeledContent("Экран ПК", value: "\(v.sourceWidth)×\(v.sourceHeight)")
                            LabeledContent("Захват", value: v.capture)
                            LabeledContent("Кодировщик", value: v.encoder)
                        }
                    } header: {
                        Text("Видео")
                    } footer: {
                        Text("Если картинка дёргается — выберите «Быстро» или 30 к/с. 120 к/с — только для мощной видеокарты. «Мгновенный штрих» — тонкая временная линия под Pencil, пока картинка с ПК догоняет.")
                    }
                }

                Section {
                    PressureCurveView(curve: settings.pressureCurve, fullAt: settings.pressureFullAt)
                        .frame(height: 140)
                        .listRowInsets(EdgeInsets(top: 12, leading: 16, bottom: 12, trailing: 16))
                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            Text("Кривая")
                            Spacer()
                            Text(curveLabel).foregroundStyle(.secondary)
                        }
                        Slider(value: $settings.pressureCurve, in: 0.4...2.5)
                    }
                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            Text("100% нажима при силе")
                            Spacer()
                            Text("\(Int((settings.pressureFullAt * 100).rounded()))%").foregroundStyle(.secondary)
                        }
                        Slider(value: $settings.pressureFullAt, in: 0.3...1.0)
                    }
                    Button("Сбросить нажим") {
                        settings.resetPressure()
                    }
                } header: {
                    Text("Нажим")
                } footer: {
                    Text("Кривая левее — мягче: толстая линия получается при лёгком нажиме. Правее — жёстче.")
                }

                Section {
                    Picker("Двойной тап", selection: $settings.doubleTapAction) {
                        ForEach(PencilAction.tapChoices) { action in
                            Text(action.title).tag(action)
                        }
                    }
                    Picker("Сжатие", selection: $settings.squeezeAction) {
                        ForEach(PencilAction.allCases) { action in
                            Text(action.title).tag(action)
                        }
                    }
                    Toggle("Тактильный отклик в ручке", isOn: $settings.haptics)
                } header: {
                    Text("Apple Pencil Pro")
                }

                Section {
                    Picker("Пальцы", selection: $settings.fingerMode) {
                        ForEach(FingerMode.allCases) { m in
                            Text(m.title).tag(m)
                        }
                    }
                    .pickerStyle(.segmented)
                } header: {
                    Text("Пальцы")
                } footer: {
                    Text(settings.fingerMode.details)
                }

                Section {
                    Picker("Боковая панель", selection: $settings.panelSide) {
                        ForEach(PanelSide.allCases) { s in
                            Text(s.title).tag(s)
                        }
                    }
                    .pickerStyle(.segmented)
                    NavigationLink {
                        ProfilesView()
                    } label: {
                        LabeledContent("Профили кнопок", value: profiles.active.name)
                    }
                } header: {
                    Text("Кнопки")
                } footer: {
                    Text("Панель и радиальное меню сами меняются под программу, открытую на ПК: Photoshop, Krita, Clip Studio Paint или остальные.")
                }

                Section {
                    Toggle("Сохранять пропорции монитора", isOn: $settings.keepAspect)
                    Toggle("Показывать точку пера", isOn: $settings.showPenDot)
                    if let t = link.target {
                        LabeledContent("Область на ПК", value: "\(t.width)×\(t.height)")
                    }
                } header: {
                    Text("Рабочая область")
                } footer: {
                    Text("Какой монитор ПК управляется пером — выбирается в окне ComboPad на ПК: «Перо и экран».")
                }

                Section {
                    Toggle("Подключение по Wi-Fi", isOn: $settings.allowWiFi)
                    if settings.allowWiFi {
                        LabeledContent("Адрес iPad", value: NetInfo.wifiAddress() ?? "нет Wi-Fi")
                    }
                    Button {
                        settings.allowWiFi = true
                        link.startPairing()
                        dismiss()
                    } label: {
                        Label("Подключить ПК по Wi-Fi (код)", systemImage: "wifi")
                    }
                    .disabled(link.isConnected)
                } header: {
                    Text("Подключение")
                } footer: {
                    Text("По кабелю работает всегда, задержка меньше. Для Wi-Fi ПК нужно один раз привязать: кабелем или кнопкой выше — на iPad и ПК появится одинаковый код, его нужно подтвердить на обоих. Дальше ПК находит iPad в сети сам. Связь по Wi-Fi зашифрована, чужие устройства подключиться не смогут.\(link.isConnected ? " Чтобы привязать другой ПК, сначала отключите этот." : "")")
                }

                Section {
                    LabeledContent("Версия", value: appVersion)
                    Button("Показать знакомство ещё раз") {
                        dismiss()
                        DispatchQueue.main.asyncAfter(deadline: .now() + 0.4) {
                            settings.onboardingDone = false
                        }
                    }
                }
            }
            .navigationTitle("Настройки")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Готово") { dismiss() }
                }
            }
        }
    }

    private var curveLabel: String {
        let c = settings.pressureCurve
        if c < 0.85 { return "мягкая" }
        if c > 1.2 { return "жёсткая" }
        return "обычная"
    }

    private var connectionLine: String {
        switch link.status {
        case .connected(let peer): return "Подключено: \(peer)"
        case .connecting: return "Подключение…"
        default: return "ПК не подключён"
        }
    }

    private var appVersion: String {
        (Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String) ?? "—"
    }
}

/// График: сила касания Pencil -> нажим в Windows.
struct PressureCurveView: View {
    let curve: Double
    let fullAt: Double

    var body: some View {
        Canvas { ctx, size in
            let rect = CGRect(origin: .zero, size: size).insetBy(dx: 1, dy: 1)

            var grid = Path()
            for i in 1..<4 {
                let x = rect.minX + rect.width * CGFloat(i) / 4
                let y = rect.minY + rect.height * CGFloat(i) / 4
                grid.move(to: CGPoint(x: x, y: rect.minY))
                grid.addLine(to: CGPoint(x: x, y: rect.maxY))
                grid.move(to: CGPoint(x: rect.minX, y: y))
                grid.addLine(to: CGPoint(x: rect.maxX, y: y))
            }
            ctx.stroke(grid, with: .color(Color.secondary.opacity(0.25)), lineWidth: 1)
            ctx.stroke(Path(roundedRect: rect, cornerRadius: 8), with: .color(Color.secondary.opacity(0.4)),
                       lineWidth: 1)

            var path = Path()
            let steps = 64
            for i in 0...steps {
                let f = Double(i) / Double(steps)  // доля максимальной силы
                let raw = min(f / max(fullAt, 0.1), 1)
                let p = pow(raw, curve)
                let pt = CGPoint(x: rect.minX + rect.width * CGFloat(f), y: rect.maxY - rect.height * CGFloat(p))
                if i == 0 {
                    path.move(to: pt)
                } else {
                    path.addLine(to: pt)
                }
            }
            ctx.stroke(path, with: .color(Brand.accent), lineWidth: 2.5)
        }
    }
}
