import SwiftUI

/// Подключение ПК по Wi-Fi без кабеля: поиск, одинаковый код на двух экранах, итог.
struct PairingView: View {
    @EnvironmentObject private var link: PCLink

    var body: some View {
        VStack(spacing: 18) {
            switch link.pairing {
            case .off:
                EmptyView()
            case .searching:
                searching
            case .confirm(let code, let pc):
                confirm(code: code, pc: pc)
            case .waitingPC(let code, let pc):
                waitingPC(code: code, pc: pc)
            case .done(let pc):
                done(pc: pc)
            case .failed(let text):
                failed(text)
            }
        }
        .frame(maxWidth: 520)
        .brandCard(padding: 34, radius: 30)
        .padding(24)
        .frame(maxWidth: .infinity, maxHeight: .infinity)
        .background(Color.black.opacity(0.35).ignoresSafeArea())
    }

    // MARK: - Состояния

    private var searching: some View {
        VStack(spacing: 18) {
            ZStack {
                BrandIcon(systemName: "wifi", size: 64)
                ProgressView()
                    .controlSize(.large)
                    .tint(Brand.accent)
                    .offset(x: 46, y: 26)
            }
            title("Ищу ПК в сети Wi-Fi…")
            VStack(alignment: .leading, spacing: 10) {
                line("На ПК должен быть запущен ComboPad.")
                line("ПК и iPad — в одной сети Wi-Fi (ПК может быть подключён к тому же роутеру проводом).")
                line("Когда ПК найдёт iPad, на обоих экранах появится одинаковый код.")
            }
            if let ip = NetInfo.wifiAddress() {
                caption("Адрес iPad в сети: \(ip)")
            } else {
                Text("iPad не подключён к Wi-Fi — включи Wi-Fi в настройках iPad.")
                    .font(.footnote)
                    .foregroundStyle(Brand.warn)
                    .multilineTextAlignment(.center)
            }
            Button("Отмена") { link.cancelPairing() }
                .buttonStyle(BrandButtonStyle(prominent: false))
        }
    }

    private func confirm(code: String, pc: String) -> some View {
        VStack(spacing: 18) {
            BrandIcon(systemName: "desktopcomputer", size: 64)
            title("Подключить «\(pc)»?")
            CodeDigits(code: code)
                .padding(.vertical, 4)
            Text("Такой же код должен быть сейчас на экране ПК.\nЕсли коды разные — нажми «Отмена».")
                .font(.system(size: 16))
                .foregroundStyle(Brand.muted)
                .multilineTextAlignment(.center)
            HStack(spacing: 12) {
                Button {
                    link.answerPairingCode(matches: false)
                } label: {
                    Text("Отмена").frame(minWidth: 110)
                }
                .buttonStyle(BrandButtonStyle(prominent: false))

                Button {
                    link.answerPairingCode(matches: true)
                } label: {
                    Label("Код совпадает", systemImage: "checkmark").frame(minWidth: 170)
                }
                .buttonStyle(BrandButtonStyle())
            }
            .padding(.top, 4)
        }
    }

    private func waitingPC(code: String, pc: String) -> some View {
        VStack(spacing: 18) {
            CodeDigits(code: code, cell: 46)
                .opacity(0.55)
            ProgressView()
                .tint(Brand.accent)
            title("Теперь нажми «Код совпадает» на ПК")
            caption("Окно с этим же кодом открыто на «\(pc)».")
            Button("Отмена") { link.cancelPairing() }
                .buttonStyle(BrandButtonStyle(prominent: false))
        }
    }

    private func done(pc: String) -> some View {
        VStack(spacing: 16) {
            BrandIcon(systemName: "checkmark", size: 64, tint: Brand.ok)
            title("«\(pc)» подключён по Wi-Fi")
            caption("В следующий раз ПК найдёт iPad в сети сам — ничего нажимать не нужно.")
            Button("Готово") { link.dismissPairingMessage() }
                .buttonStyle(BrandButtonStyle())
        }
    }

    private func failed(_ text: String) -> some View {
        VStack(spacing: 16) {
            BrandIcon(systemName: "exclamationmark.triangle.fill", size: 64, tint: Brand.warn)
            title("Не получилось подключить")
            Text(text)
                .font(.system(size: 16))
                .foregroundStyle(Brand.text.opacity(0.85))
                .multilineTextAlignment(.center)
                .fixedSize(horizontal: false, vertical: true)
            HStack(spacing: 12) {
                Button("Закрыть") { link.dismissPairingMessage() }
                    .buttonStyle(BrandButtonStyle(prominent: false))
                Button("Ещё раз") { link.startPairing() }
                    .buttonStyle(BrandButtonStyle())
            }
        }
    }

    // MARK: - Детали

    private func title(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 23, weight: .semibold))
            .foregroundStyle(Brand.text)
            .multilineTextAlignment(.center)
    }

    private func caption(_ text: String) -> some View {
        Text(text)
            .font(.footnote)
            .foregroundStyle(Brand.muted)
            .multilineTextAlignment(.center)
    }

    private func line(_ text: String) -> some View {
        HStack(alignment: .top, spacing: 10) {
            Circle()
                .fill(Brand.accent)
                .frame(width: 6, height: 6)
                .padding(.top, 8)
            Text(text)
                .font(.system(size: 16))
                .foregroundStyle(Brand.text.opacity(0.88))
                .fixedSize(horizontal: false, vertical: true)
        }
    }
}
