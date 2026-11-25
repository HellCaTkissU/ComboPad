import SwiftUI
import UIKit

struct ContentView: View {
    @EnvironmentObject private var link: PCLink
    @EnvironmentObject private var settings: AppSettings
    @EnvironmentObject private var penState: PenState
    @EnvironmentObject private var profiles: ProfileStore
    @Environment(\.scenePhase) private var scenePhase
    @State private var showSettings = false

    var body: some View {
        ZStack {
            PenSurface(target: link.target, keepAspect: settings.keepAspect, connected: link.isConnected,
                       mode: settings.mode, panelSide: settings.panelSide, fingerMode: settings.fingerMode)
                .ignoresSafeArea()

            if showPanel {
                HStack(spacing: 0) {
                    if settings.panelSide == .right { Spacer(minLength: 0) }
                    SidePanel()
                    if settings.panelSide == .left { Spacer(minLength: 0) }
                }
                .padding(.horizontal, 12)
                .padding(.top, settings.mode == .monitor ? 0 : 64)
                .transition(.opacity)
            }

            if showBar {
                VStack(spacing: 0) {
                    TopBar(showSettings: $showSettings)
                        .background(settings.mode == .monitor ? Color.black.opacity(0.55) : Color.clear)
                    Spacer(minLength: 0)
                }
                .transition(.move(edge: .top).combined(with: .opacity))
            }

            if link.pairing != .off {
                PairingView()  // подключение ПК по Wi-Fi кодом
            } else if !link.isConnected {
                WaitingView()  // карточка с кнопкой «Подключить по Wi-Fi»; вокруг неё касания проходят дальше
            } else if settings.mode.hasVideo, let error = link.videoError {
                VideoErrorView(text: error)
                    .allowsHitTesting(false)
            } else if settings.mode.hasVideo, let notice = link.videoNotice {
                NoticeView(text: notice)
                    .allowsHitTesting(false)
            }

            if let toast = penState.toast {
                ToastView(text: toast)
                    .allowsHitTesting(false)
                    .transition(.opacity)
            }
        }
        .background(Color.black)
        .animation(.easeOut(duration: 0.15), value: penState.toast)
        .animation(.easeOut(duration: 0.2), value: showBar)
        .animation(.easeOut(duration: 0.2), value: showPanel)
        .statusBarHidden(true)
        .persistentSystemOverlays(.hidden)
        .defersSystemGestures(on: .all)
        .sheet(isPresented: $showSettings) {
            SettingsView()
                .environmentObject(settings)
                .environmentObject(link)
                .environmentObject(profiles)
        }
        .fullScreenCover(isPresented: Binding(get: { !settings.onboardingDone },
                                              set: { shown in if !shown { settings.onboardingDone = true } })) {
            OnboardingView { settings.onboardingDone = true }
        }
        .onAppear {
            pushSettings()
            if settings.mode == .monitor { hideBarSoon() }
        }
        .onChange(of: settings.mode) {
            pushSettings()
            penState.barVisible = true
            if settings.mode == .monitor { hideBarSoon() }
        }
        .onChange(of: settings.videoQuality) { pushSettings() }
        .onChange(of: settings.videoFps) { pushSettings() }
        .onChange(of: settings.monitorScale) { pushSettings() }
        .onChange(of: settings.monitorPosition) { pushSettings() }
        .onChange(of: settings.allowWiFi) {
            link.setAllowWiFi(settings.allowWiFi)
        }
        .onChange(of: scenePhase) {
            if scenePhase == .active {
                UIApplication.shared.isIdleTimerDisabled = true
                link.ensureListening()
            }
        }
    }

    /// В режиме «Монитор» панель прячется — экран целиком под Windows.
    private var showBar: Bool {
        settings.mode != .monitor || penState.barVisible || !link.isConnected
    }

    /// Боковая панель кнопок: только при подключении; в «Мониторе» — вместе с верхней панелью.
    private var showPanel: Bool {
        link.isConnected && settings.panelSide != .hidden && (settings.mode != .monitor || penState.barVisible)
    }

    private func pushSettings() {
        link.applySettings(mode: settings.mode, quality: settings.videoQuality, fps: settings.videoFps,
                           monitorScale: settings.monitorScale, monitorPosition: settings.monitorPosition)
    }

    private func hideBarSoon() {
        DispatchQueue.main.asyncAfter(deadline: .now() + 3) {
            guard settings.mode == .monitor, !showSettings else { return }
            penState.barVisible = false
            penState.flash("Тап четырьмя пальцами — показать панель")
        }
    }
}

/// ПК готовит видео или второй монитор — показываем, что происходит.
struct NoticeView: View {
    let text: String

    var body: some View {
        VStack(spacing: 14) {
            ProgressView()
                .controlSize(.large)
                .tint(Color.white)
            Text(text)
                .font(.system(size: 17, weight: .medium))
                .foregroundStyle(Color.white.opacity(0.9))
                .multilineTextAlignment(.center)
        }
        .padding(28)
        .frame(maxWidth: 480)
        .background(Color(white: 0.1).opacity(0.92), in: RoundedRectangle(cornerRadius: 22, style: .continuous))
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

/// Видео на ПК не запустилось — объясняем почему.
struct VideoErrorView: View {
    let text: String

    var body: some View {
        VStack(spacing: 12) {
            Image(systemName: "exclamationmark.triangle.fill")
                .font(.system(size: 34))
                .foregroundStyle(Color.orange)
            Text("Видео недоступно")
                .font(.system(size: 20, weight: .semibold))
                .foregroundStyle(Color.white)
            Text(text)
                .font(.system(size: 15))
                .foregroundStyle(Color.white.opacity(0.8))
                .multilineTextAlignment(.center)
            Text("Перо при этом работает. Переключитесь на «Планшет» или проверьте ПК: меню значка → «Проверить видео».")
                .font(.footnote)
                .foregroundStyle(Color.white.opacity(0.55))
                .multilineTextAlignment(.center)
        }
        .padding(28)
        .frame(maxWidth: 520)
        .background(Color(white: 0.1).opacity(0.92), in: RoundedRectangle(cornerRadius: 22, style: .continuous))
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

/// Строка сверху: состояние связи, задержка, ластик, настройки.
struct TopBar: View {
    @EnvironmentObject private var link: PCLink
    @EnvironmentObject private var penState: PenState
    @EnvironmentObject private var settings: AppSettings
    @Binding var showSettings: Bool

    var body: some View {
        HStack(spacing: 10) {
            HStack(spacing: 8) {
                Circle()
                    .fill(dotColor)
                    .frame(width: 9, height: 9)
                Text(statusText)
                    .font(.system(size: 14, weight: .medium))
                    .foregroundStyle(Color.white.opacity(0.85))
                    .lineLimit(1)
                if link.isConnected, let rtt = link.rttMs {
                    Text("\(Int(rtt.rounded())) мс")
                        .font(.system(size: 13).monospacedDigit())
                        .foregroundStyle(Color.white.opacity(0.5))
                }
                if link.isConnected && settings.mode.hasVideo && link.videoInfo != nil {
                    Text("\(link.videoFps) к/с")
                        .font(.system(size: 13).monospacedDigit())
                        .foregroundStyle(Color.white.opacity(0.5))
                }
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 7)
            .background(Color.white.opacity(0.08), in: Capsule())

            Picker("Режим", selection: $settings.mode) {
                ForEach(WorkMode.allCases) { m in
                    Label(m.title, systemImage: m.icon).tag(m)
                }
            }
            .pickerStyle(.segmented)
            .frame(width: 340)

            if penState.eraser {
                Label("Ластик", systemImage: "eraser.fill")
                    .font(.system(size: 14, weight: .semibold))
                    .foregroundStyle(Color.pink)
                    .padding(.horizontal, 12)
                    .padding(.vertical, 7)
                    .background(Color.pink.opacity(0.15), in: Capsule())
            }

            Spacer()

            Button {
                showSettings = true
            } label: {
                Image(systemName: "gearshape.fill")
                    .font(.system(size: 18, weight: .semibold))
                    .foregroundStyle(Color.white.opacity(0.8))
                    .frame(width: 40, height: 40)
                    .background(Color.white.opacity(0.08), in: Circle())
            }
            .accessibilityLabel("Настройки")
        }
        .padding(.horizontal, 20)
        .padding(.top, 12)
        .frame(height: 64, alignment: .top)
    }

    private var statusText: String {
        switch link.status {
        case .starting: return "Запуск…"
        case .waiting: return "Ждём ПК"
        case .connecting: return "Подключение…"
        case .connected(let peer): return peer
        case .failed: return "Ошибка"
        }
    }

    private var dotColor: Color {
        switch link.status {
        case .connected: return .green
        case .failed: return .red
        default: return .orange
        }
    }
}

/// Подсказка, пока ПК не подключён.
struct WaitingView: View {
    @EnvironmentObject private var link: PCLink
    @EnvironmentObject private var settings: AppSettings

    var body: some View {
        VStack(spacing: 18) {
            Image(systemName: "cable.connector")
                .font(.system(size: 44, weight: .light))
                .foregroundStyle(Color.white.opacity(0.7))
            Text(title)
                .font(.system(size: 24, weight: .semibold))
                .foregroundStyle(Color.white)
            VStack(alignment: .leading, spacing: 10) {
                step(1, "Запустите ComboPad на Windows — у часов появится значок.")
                step(2, "Подключите iPad кабелем к ПК.")
                step(3, "Если iPad спросит «Доверять этому компьютеру?» — нажмите «Доверять».")
            }
            HStack(spacing: 10) {
                Rectangle().fill(Color.white.opacity(0.15)).frame(height: 1)
                Text("или без кабеля")
                    .font(.footnote)
                    .foregroundStyle(Color.white.opacity(0.5))
                    .fixedSize()
                Rectangle().fill(Color.white.opacity(0.15)).frame(height: 1)
            }
            Button {
                settings.allowWiFi = true
                link.startPairing()
            } label: {
                Label("Подключить ПК по Wi-Fi", systemImage: "wifi")
                    .font(.system(size: 17, weight: .semibold))
                    .frame(maxWidth: .infinity)
                    .padding(.vertical, 6)
            }
            .buttonStyle(.borderedProminent)
            Text("ПК и iPad в одной сети Wi-Fi. На обоих экранах появится одинаковый код — подтвердите его.")
                .font(.footnote)
                .foregroundStyle(Color.white.opacity(0.6))
                .multilineTextAlignment(.center)
            if let message = link.errorMessage {
                Text(message)
                    .font(.footnote)
                    .foregroundStyle(Color.red.opacity(0.9))
                    .multilineTextAlignment(.center)
            }
            if settings.allowWiFi {
                Text(wifiHint)
                    .font(.footnote)
                    .foregroundStyle(Color.white.opacity(0.6))
                    .multilineTextAlignment(.center)
            }
        }
        .padding(32)
        .frame(maxWidth: 520)
        .background(Color(white: 0.1).opacity(0.92), in: RoundedRectangle(cornerRadius: 24, style: .continuous))
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    private var title: String {
        link.status == .connecting ? "Подключение…" : "Ждём ПК"
    }

    private var wifiHint: String {
        if let ip = NetInfo.wifiAddress() {
            return "Wi-Fi включён (\(ip)). Если iPad уже подключался к этому ПК (кабелем или кодом), ПК найдёт его в сети сам."
        }
        return "Wi-Fi включён в настройках, но iPad не подключён к сети Wi-Fi."
    }

    private func step(_ n: Int, _ text: String) -> some View {
        HStack(alignment: .top, spacing: 10) {
            Text("\(n)")
                .font(.system(size: 13, weight: .bold))
                .foregroundStyle(Color.black)
                .frame(width: 22, height: 22)
                .background(Color.white.opacity(0.85), in: Circle())
            Text(text)
                .font(.system(size: 16))
                .foregroundStyle(Color.white.opacity(0.85))
                .fixedSize(horizontal: false, vertical: true)
        }
    }
}

/// Короткая подсказка снизу («Отмена», «Ластик»…).
struct ToastView: View {
    let text: String

    var body: some View {
        Text(text)
            .font(.system(size: 17, weight: .semibold))
            .foregroundStyle(Color.white)
            .padding(.horizontal, 18)
            .padding(.vertical, 10)
            .background(Color(white: 0.18).opacity(0.95), in: Capsule())
            .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .bottom)
            .padding(.bottom, 40)
    }
}
