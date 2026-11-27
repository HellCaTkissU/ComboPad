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

            // Смена языка перерисовывает все надписи поверх; поверхность пера (и видео) не трогаем.
            overlays
                .id(settings.language)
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
                .environmentObject(settings)
        }
        .onAppear {
            pushSettings()
            if settings.mode == .monitor { hideBarSoon() }
            if DemoScreen.name == "settings" { showSettings = true }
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

    /// Всё, что поверх поверхности пера: фон ожидания, панели, карточки, подсказки.
    private var overlays: some View {
        ZStack {
            if !link.isConnected {
                BrandBackground()
                    .allowsHitTesting(false)  // касания проходят к поверхности пера
                    .transition(.opacity)
            }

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
                VideoErrorView(text: L10n.fromPC(error))
                    .allowsHitTesting(false)
            } else if settings.mode.hasVideo, let notice = link.videoNotice {
                NoticeView(text: L10n.fromPC(notice))
                    .allowsHitTesting(false)
            }

            if let toast = penState.toast {
                ToastView(text: toast)
                    .allowsHitTesting(false)
                    .transition(.opacity)
            }
        }
        .frame(maxWidth: .infinity, maxHeight: .infinity)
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
            penState.flash(tr("Тап четырьмя пальцами — показать панель", "Tap with four fingers to show the panel"))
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
                .tint(Brand.accent)
            Text(text)
                .font(.system(size: 17, weight: .medium))
                .foregroundStyle(Brand.text)
                .multilineTextAlignment(.center)
        }
        .frame(maxWidth: 420)
        .brandCard(padding: 30, radius: 24)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }
}

/// Видео на ПК не запустилось — объясняем почему.
struct VideoErrorView: View {
    let text: String

    var body: some View {
        VStack(spacing: 12) {
            BrandIcon(systemName: "exclamationmark.triangle.fill", size: 56, tint: Brand.warn)
            Text(tr("Видео недоступно", "Video unavailable"))
                .font(.system(size: 21, weight: .semibold))
                .foregroundStyle(Brand.text)
            Text(text)
                .font(.system(size: 15))
                .foregroundStyle(Brand.text.opacity(0.85))
                .multilineTextAlignment(.center)
            Text(tr("Перо при этом работает. Переключитесь на «Планшет» или проверьте ПК: окно ComboPad → «Второй монитор» → «Проверить видео».", "The pen still works. Switch to Tablet or check the PC: ComboPad window → Second monitor → Test video."))
                .font(.footnote)
                .foregroundStyle(Brand.muted)
                .multilineTextAlignment(.center)
        }
        .frame(maxWidth: 480)
        .brandCard(padding: 30, radius: 24)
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
                    Text(tr("\(Int(rtt.rounded())) мс", "\(Int(rtt.rounded())) ms"))
                        .font(.system(size: 13).monospacedDigit())
                        .foregroundStyle(Color.white.opacity(0.5))
                }
                if link.isConnected && settings.mode.hasVideo && link.videoInfo != nil {
                    Text(tr("\(link.videoFps) к/с", "\(link.videoFps) fps"))
                        .font(.system(size: 13).monospacedDigit())
                        .foregroundStyle(Color.white.opacity(0.5))
                }
            }
            .padding(.horizontal, 12)
            .padding(.vertical, 7)
            .background(Color.white.opacity(0.08), in: Capsule())

            Picker(tr("Режим", "Mode"), selection: $settings.mode) {
                ForEach(WorkMode.allCases) { m in
                    Label(m.title, systemImage: m.icon).tag(m)
                }
            }
            .pickerStyle(.segmented)
            .frame(width: 340)

            if penState.eraser {
                Label(tr("Ластик", "Eraser"), systemImage: "eraser.fill")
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
            .accessibilityLabel(tr("Настройки", "Settings"))
        }
        .padding(.horizontal, 20)
        .padding(.top, 12)
        .frame(height: 64, alignment: .top)
    }

    private var statusText: String {
        switch link.status {
        case .starting: return tr("Запуск…", "Starting…")
        case .waiting: return tr("Ждём ПК", "Waiting for the PC")
        case .connecting: return tr("Подключение…", "Connecting…")
        case .connected(let peer): return peer
        case .failed: return tr("Ошибка", "Error")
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

/// Экран, пока ПК не подключён: два способа подключения — кабель и Wi-Fi.
struct WaitingView: View {
    @EnvironmentObject private var link: PCLink
    @EnvironmentObject private var settings: AppSettings

    var body: some View {
        VStack(alignment: .leading, spacing: 24) {
            HStack(spacing: 18) {
                BrandLogo(size: 68)
                VStack(alignment: .leading, spacing: 4) {
                    Text(title)
                        .font(.system(size: 30, weight: .bold))
                        .foregroundStyle(Brand.text)
                    HStack(spacing: 8) {
                        if link.status == .connecting {
                            ProgressView().controlSize(.small).tint(Brand.warn)
                        } else {
                            Circle().fill(Brand.warn).frame(width: 8, height: 8)
                        }
                        Text(subtitle)
                            .font(.system(size: 16))
                            .foregroundStyle(Brand.muted)
                    }
                }
            }

            ViewThatFits(in: .horizontal) {
                HStack(alignment: .top, spacing: 16) { cableCard; wifiCard }
                VStack(spacing: 16) { cableCard; wifiCard }
            }

            if let message = link.errorMessage {
                Label(message, systemImage: "exclamationmark.triangle.fill")
                    .font(.footnote)
                    .foregroundStyle(Color.red.opacity(0.9))
            }
        }
        .frame(maxWidth: 820)
        .brandCard(padding: 32, radius: 30)
        .padding(24)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    private var title: String {
        link.status == .connecting ? tr("Подключение…", "Connecting…") : tr("Ждём ПК", "Waiting for the PC")
    }

    private var subtitle: String {
        link.status == .connecting ? tr("ПК найден, устанавливаем связь", "PC found, connecting") : tr("Запустите ComboPad на компьютере с Windows", "Start ComboPad on your Windows PC")
    }

    private var cableCard: some View {
        VStack(alignment: .leading, spacing: 14) {
            BrandIcon(systemName: "cable.connector")
            Text(tr("Кабелем", "With a cable"))
                .font(.system(size: 20, weight: .semibold))
                .foregroundStyle(Brand.text)
            Text(tr("Меньше задержка, iPad заряжается", "Lower latency, and the iPad charges"))
                .font(.system(size: 14))
                .foregroundStyle(Brand.muted)
            VStack(alignment: .leading, spacing: 10) {
                step(1, tr("Откройте ComboPad на ПК.", "Open ComboPad on the PC."))
                step(2, tr("Подключите iPad кабелем USB-C.", "Connect the iPad with a USB-C cable."))
                step(3, tr("Если iPad спросит «Доверять этому компьютеру?» — нажмите «Доверять».", "If the iPad asks “Trust This Computer?”, tap Trust."))
            }
            .padding(.top, 2)
        }
        .padding(20)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(Brand.card2, in: RoundedRectangle(cornerRadius: 20, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 20, style: .continuous).strokeBorder(Brand.line, lineWidth: 1))
    }

    private var wifiCard: some View {
        VStack(alignment: .leading, spacing: 14) {
            BrandIcon(systemName: "wifi")
            Text(tr("По Wi-Fi", "Over Wi-Fi"))
                .font(.system(size: 20, weight: .semibold))
                .foregroundStyle(Brand.text)
            Text(tr("Без проводов: ПК и iPad в одной сети. Связь зашифрована.", "No wires: the PC and the iPad on the same network. The connection is encrypted."))
                .font(.system(size: 14))
                .foregroundStyle(Brand.muted)
                .fixedSize(horizontal: false, vertical: true)
            Button {
                settings.allowWiFi = true
                link.startPairing()
            } label: {
                Label(tr("Подключить ПК по Wi-Fi", "Connect the PC over Wi-Fi"), systemImage: "wifi")
            }
            .buttonStyle(BrandButtonStyle(wide: true))
            .padding(.top, 2)
            Text(wifiHint)
                .font(.footnote)
                .foregroundStyle(Brand.muted)
                .fixedSize(horizontal: false, vertical: true)
        }
        .padding(20)
        .frame(maxWidth: .infinity, alignment: .leading)
        .background(Brand.card2, in: RoundedRectangle(cornerRadius: 20, style: .continuous))
        .overlay(RoundedRectangle(cornerRadius: 20, style: .continuous).strokeBorder(Brand.line, lineWidth: 1))
    }

    private var wifiHint: String {
        if !settings.allowWiFi {
            return tr("На iPad и ПК появится одинаковый код — подтвердите его на обоих.", "The same code will appear on the iPad and the PC — confirm it on both.")
        }
        if let ip = NetInfo.wifiAddress() {
            return tr("iPad в сети: \(ip). Если он уже подключался к этому ПК, ПК найдёт его сам.", "iPad address: \(ip). If it has connected to this PC before, the PC will find it by itself.")
        }
        return tr("iPad не подключён к Wi-Fi — включите Wi-Fi в настройках iPad.", "The iPad isn't on Wi-Fi — turn on Wi-Fi in iPad Settings.")
    }

    private func step(_ n: Int, _ text: String) -> some View {
        HStack(alignment: .top, spacing: 10) {
            Text("\(n)")
                .font(.system(size: 12, weight: .bold))
                .foregroundStyle(Brand.accent)
                .frame(width: 22, height: 22)
                .background(Brand.accent.opacity(0.14), in: Circle())
            Text(text)
                .font(.system(size: 15))
                .foregroundStyle(Brand.text.opacity(0.9))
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
