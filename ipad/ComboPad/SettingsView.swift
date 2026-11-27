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
                    Picker("Язык · Language", selection: $settings.language) {
                        ForEach(AppLanguage.allCases) { l in
                            Text(l.title).tag(l)
                        }
                    }
                    .pickerStyle(.segmented)
                } header: {
                    Text("Язык · Language")
                }

                Section {
                    Picker(tr("Режим", "Mode"), selection: $settings.mode) {
                        ForEach(WorkMode.allCases) { m in
                            Label(m.title, systemImage: m.icon).tag(m)
                        }
                    }
                    .pickerStyle(.segmented)
                    Text(settings.mode.subtitle)
                        .font(.footnote)
                        .foregroundStyle(.secondary)
                } header: {
                    Text(tr("Режим", "Mode"))
                }

                if settings.mode == .monitor {
                    Section {
                        Picker(tr("Расположение", "Position"), selection: $settings.monitorPosition) {
                            ForEach(MonitorPosition.allCases) { p in
                                Text(p.title).tag(p)
                            }
                        }
                        .pickerStyle(.segmented)
                        Picker(tr("Масштаб интерфейса Windows", "Windows scaling"), selection: $settings.monitorScale) {
                            Text(tr("Не менять", "Don't change")).tag(0)
                            ForEach([150, 175, 200, 225, 250], id: \.self) { v in
                                Text("\(v)%").tag(v)
                            }
                        }
                        if let t = link.target, link.videoInfo != nil {
                            LabeledContent(tr("Монитор на ПК", "Monitor on the PC"), value: "\(t.width)×\(t.height)")
                        }
                    } header: {
                        Text(tr("Второй монитор", "Second monitor"))
                    } footer: {
                        Text(tr("Монитор появляется в Windows, пока iPad подключён в этом режиме, и исчезает через 15 секунд после отключения. Разрешение — как у экрана iPad; повернёшь iPad — повернётся и монитор. Нужен драйвер Parsec VDD на ПК (окно ComboPad → «Второй монитор»).", "The monitor appears in Windows while the iPad is connected in this mode and disappears 15 seconds after it disconnects. Its resolution matches the iPad screen; rotate the iPad and the monitor rotates too. Needs the Parsec VDD driver on the PC (ComboPad window → Second monitor)."))
                    }
                }

                if settings.mode.hasVideo {
                    Section {
                        Picker(tr("Качество", "Quality"), selection: $settings.videoQuality) {
                            ForEach(VideoQuality.allCases) { q in
                                Text(q.title).tag(q)
                            }
                        }
                        .pickerStyle(.segmented)
                        Text(settings.videoQuality.details)
                            .font(.footnote)
                            .foregroundStyle(.secondary)
                        Picker(tr("Частота кадров", "Frame rate"), selection: $settings.videoFps) {
                            Text(tr("30 к/с", "30 fps")).tag(30)
                            Text(tr("60 к/с", "60 fps")).tag(60)
                            Text(tr("120 к/с", "120 fps")).tag(120)
                        }
                        .pickerStyle(.segmented)
                        Toggle(tr("Мгновенный штрих", "Instant ink"), isOn: $settings.wetInk)
                        if let v = link.videoInfo {
                            LabeledContent(tr("Видео", "Video"), value: "\(v.width)×\(v.height)")
                            LabeledContent(tr("Экран ПК", "PC screen"), value: "\(v.sourceWidth)×\(v.sourceHeight)")
                            LabeledContent(tr("Захват", "Capture"), value: L10n.fromPC(v.capture))
                            LabeledContent(tr("Кодировщик", "Encoder"), value: L10n.fromPC(v.encoder))
                        }
                    } header: {
                        Text(tr("Видео", "Video"))
                    } footer: {
                        Text(tr("Если картинка дёргается — выберите «Быстро» или 30 к/с. 120 к/с — только для мощной видеокарты. «Мгновенный штрих» — тонкая временная линия под Pencil, пока картинка с ПК догоняет.", "If the picture stutters, choose Fast or 30 fps. 120 fps is only for a powerful graphics card. Instant ink draws a thin temporary line under the Pencil while the picture from the PC catches up."))
                    }
                }

                Section {
                    PressureCurveView(curve: settings.pressureCurve, fullAt: settings.pressureFullAt)
                        .frame(height: 140)
                        .listRowInsets(EdgeInsets(top: 12, leading: 16, bottom: 12, trailing: 16))
                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            Text(tr("Кривая", "Curve"))
                            Spacer()
                            Text(curveLabel).foregroundStyle(.secondary)
                        }
                        Slider(value: $settings.pressureCurve, in: 0.4...2.5)
                    }
                    VStack(alignment: .leading, spacing: 6) {
                        HStack {
                            Text(tr("100% нажима при силе", "100% pressure at force"))
                            Spacer()
                            Text("\(Int((settings.pressureFullAt * 100).rounded()))%").foregroundStyle(.secondary)
                        }
                        Slider(value: $settings.pressureFullAt, in: 0.3...1.0)
                    }
                    Button(tr("Сбросить нажим", "Reset pressure")) {
                        settings.resetPressure()
                    }
                } header: {
                    Text(tr("Нажим", "Pressure"))
                } footer: {
                    Text(tr("Кривая левее — мягче: толстая линия получается при лёгком нажиме. Правее — жёстче.", "Move the curve left for softer (a thick line with light pressure), right for firmer."))
                }

                Section {
                    Picker(tr("Двойной тап", "Double-tap"), selection: $settings.doubleTapAction) {
                        ForEach(PencilAction.tapChoices) { action in
                            Text(action.title).tag(action)
                        }
                    }
                    Picker(tr("Сжатие", "Squeeze"), selection: $settings.squeezeAction) {
                        ForEach(PencilAction.allCases) { action in
                            Text(action.title).tag(action)
                        }
                    }
                    Toggle(tr("Тактильный отклик в ручке", "Haptic feedback in the pencil"), isOn: $settings.haptics)
                } header: {
                    Text("Apple Pencil Pro")
                }

                Section {
                    Picker(tr("Пальцы", "Fingers"), selection: $settings.fingerMode) {
                        ForEach(FingerMode.allCases) { m in
                            Text(m.title).tag(m)
                        }
                    }
                    .pickerStyle(.segmented)
                } header: {
                    Text(tr("Пальцы", "Fingers"))
                } footer: {
                    Text(settings.fingerMode.details)
                }

                Section {
                    Picker(tr("Боковая панель", "Side panel"), selection: $settings.panelSide) {
                        ForEach(PanelSide.allCases) { s in
                            Text(s.title).tag(s)
                        }
                    }
                    .pickerStyle(.segmented)
                    NavigationLink {
                        ProfilesView()
                    } label: {
                        LabeledContent(tr("Профили кнопок", "Button profiles"), value: profiles.active.displayName)
                    }
                } header: {
                    Text(tr("Кнопки", "Buttons"))
                } footer: {
                    Text(tr("Панель и радиальное меню сами меняются под программу, открытую на ПК: Photoshop, Krita, Clip Studio Paint или остальные.", "The panel and the radial menu adapt to the app open on the PC: Photoshop, Krita, Clip Studio Paint or any other."))
                }

                Section {
                    Toggle(tr("Сохранять пропорции монитора", "Keep monitor proportions"), isOn: $settings.keepAspect)
                    Toggle(tr("Показывать точку пера", "Show the pen dot"), isOn: $settings.showPenDot)
                    if let t = link.target {
                        LabeledContent(tr("Область на ПК", "Area on the PC"), value: "\(t.width)×\(t.height)")
                    }
                } header: {
                    Text(tr("Рабочая область", "Work area"))
                } footer: {
                    Text(tr("Какой монитор ПК управляется пером — выбирается в окне ComboPad на ПК: «Перо и экран».", "Which PC monitor the pen controls is chosen in the ComboPad window on the PC: Pen & screen."))
                }

                Section {
                    Toggle(tr("Подключение по Wi-Fi", "Wi-Fi connection"), isOn: $settings.allowWiFi)
                    if settings.allowWiFi {
                        LabeledContent(tr("Адрес iPad", "iPad address"), value: NetInfo.wifiAddress() ?? tr("нет Wi-Fi", "no Wi-Fi"))
                    }
                    Button {
                        settings.allowWiFi = true
                        link.startPairing()
                        dismiss()
                    } label: {
                        Label(tr("Подключить ПК по Wi-Fi (код)", "Connect the PC over Wi-Fi (code)"), systemImage: "wifi")
                    }
                    .disabled(link.isConnected)
                } header: {
                    Text(tr("Подключение", "Connection"))
                } footer: {
                    Text(tr("По кабелю работает всегда, задержка меньше. Для Wi-Fi ПК нужно один раз привязать: кабелем или кнопкой выше — на iPad и ПК появится одинаковый код, его нужно подтвердить на обоих. Дальше ПК находит iPad в сети сам. Связь по Wi-Fi зашифрована, чужие устройства подключиться не смогут.",
                            "The cable always works and has lower latency. For Wi-Fi, pair the PC once: with a cable or the button above — the same code will appear on the iPad and the PC, confirm it on both. After that the PC finds the iPad on the network by itself. The Wi-Fi connection is encrypted, other devices can't connect.")
                         + (link.isConnected ? tr(" Чтобы привязать другой ПК, сначала отключите этот.",
                                                  " To pair another PC, disconnect this one first.") : ""))
                }

                Section {
                    LabeledContent(tr("Версия", "Version"), value: appVersion)
                    Button(tr("Показать знакомство ещё раз", "Show the tour again")) {
                        dismiss()
                        DispatchQueue.main.asyncAfter(deadline: .now() + 0.4) {
                            settings.onboardingDone = false
                        }
                    }
                }
            }
            .navigationTitle(tr("Настройки", "Settings"))
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button(tr("Готово", "Done")) { dismiss() }
                }
            }
        }
    }

    private var curveLabel: String {
        let c = settings.pressureCurve
        if c < 0.85 { return tr("мягкая", "soft") }
        if c > 1.2 { return tr("жёсткая", "firm") }
        return tr("обычная", "normal")
    }

    private var connectionLine: String {
        switch link.status {
        case .connected(let peer): return tr("Подключено: \(peer)", "Connected: \(peer)")
        case .connecting: return tr("Подключение…", "Connecting…")
        default: return tr("ПК не подключён", "PC not connected")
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
