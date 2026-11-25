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
        .padding(32)
        .frame(maxWidth: 540)
        .background(Color(white: 0.1).opacity(0.95), in: RoundedRectangle(cornerRadius: 24, style: .continuous))
        .frame(maxWidth: .infinity, maxHeight: .infinity)
    }

    // MARK: - Состояния

    private var searching: some View {
        VStack(spacing: 18) {
            ProgressView()
                .controlSize(.large)
                .tint(Color.white)
            title("Ищу ПК в сети Wi-Fi…")
            VStack(alignment: .leading, spacing: 10) {
                line("На ПК должен быть запущен ComboPad — значок с пером у часов.")
                line("ПК и iPad — в одной сети Wi-Fi (ПК может быть подключён и проводом к тому же роутеру).")
                line("Когда ПК найдёт iPad, на обоих экранах появится одинаковый код.")
            }
            if let ip = NetInfo.wifiAddress() {
                caption("Адрес iPad в сети: \(ip)")
            } else {
                Text("iPad не подключён к Wi-Fi — включи Wi-Fi в настройках iPad.")
                    .font(.footnote)
                    .foregroundStyle(Color.orange)
                    .multilineTextAlignment(.center)
            }
            Button("Отмена") { link.cancelPairing() }
                .buttonStyle(.bordered)
                .tint(Color.white)
        }
    }

    private func confirm(code: String, pc: String) -> some View {
        VStack(spacing: 18) {
            Image(systemName: "desktopcomputer")
                .font(.system(size: 40, weight: .light))
                .foregroundStyle(Color.accentColor)
            title("Подключить «\(pc)»?")
            codeText(code)
            Text("Такой же код должен быть сейчас на экране ПК.\nЕсли коды разные — нажми «Отмена».")
                .font(.system(size: 16))
                .foregroundStyle(Color.white.opacity(0.8))
                .multilineTextAlignment(.center)
            HStack(spacing: 14) {
                Button {
                    link.answerPairingCode(matches: false)
                } label: {
                    Text("Отмена")
                        .frame(minWidth: 120)
                        .padding(.vertical, 6)
                }
                .buttonStyle(.bordered)
                .tint(Color.white)

                Button {
                    link.answerPairingCode(matches: true)
                } label: {
                    Text("Код совпадает")
                        .fontWeight(.semibold)
                        .frame(minWidth: 160)
                        .padding(.vertical, 6)
                }
                .buttonStyle(.borderedProminent)
            }
        }
    }

    private func waitingPC(code: String, pc: String) -> some View {
        VStack(spacing: 18) {
            codeText(code)
                .opacity(0.6)
            ProgressView()
                .tint(Color.white)
            title("Теперь нажми «Да» на ПК")
            caption("Окно с этим же кодом открыто на «\(pc)».")
            Button("Отмена") { link.cancelPairing() }
                .buttonStyle(.bordered)
                .tint(Color.white)
        }
    }

    private func done(pc: String) -> some View {
        VStack(spacing: 14) {
            Image(systemName: "checkmark.circle.fill")
                .font(.system(size: 48))
                .foregroundStyle(Color.green)
            title("«\(pc)» подключён по Wi-Fi")
            caption("В следующий раз ПК найдёт iPad в сети сам — ничего нажимать не нужно.")
            Button("Готово") { link.dismissPairingMessage() }
                .buttonStyle(.borderedProminent)
        }
    }

    private func failed(_ text: String) -> some View {
        VStack(spacing: 14) {
            Image(systemName: "exclamationmark.triangle.fill")
                .font(.system(size: 40))
                .foregroundStyle(Color.orange)
            title("Не получилось подключить")
            Text(text)
                .font(.system(size: 16))
                .foregroundStyle(Color.white.opacity(0.8))
                .multilineTextAlignment(.center)
                .fixedSize(horizontal: false, vertical: true)
            HStack(spacing: 14) {
                Button("Закрыть") { link.dismissPairingMessage() }
                    .buttonStyle(.bordered)
                    .tint(Color.white)
                Button("Ещё раз") { link.startPairing() }
                    .buttonStyle(.borderedProminent)
            }
        }
    }

    // MARK: - Детали

    private func codeText(_ code: String) -> some View {
        Text(code)
            .font(.system(size: 56, weight: .bold, design: .monospaced))
            .foregroundStyle(Color.white)
            .padding(.horizontal, 24)
            .padding(.vertical, 10)
            .background(Color.white.opacity(0.08), in: RoundedRectangle(cornerRadius: 16, style: .continuous))
            .accessibilityLabel("Код \(code)")
    }

    private func title(_ text: String) -> some View {
        Text(text)
            .font(.system(size: 22, weight: .semibold))
            .foregroundStyle(Color.white)
            .multilineTextAlignment(.center)
    }

    private func caption(_ text: String) -> some View {
        Text(text)
            .font(.footnote)
            .foregroundStyle(Color.white.opacity(0.6))
            .multilineTextAlignment(.center)
    }

    private func line(_ text: String) -> some View {
        HStack(alignment: .top, spacing: 10) {
            Circle()
                .fill(Color.white.opacity(0.7))
                .frame(width: 6, height: 6)
                .padding(.top, 8)
            Text(text)
                .font(.system(size: 16))
                .foregroundStyle(Color.white.opacity(0.85))
                .fixedSize(horizontal: false, vertical: true)
        }
    }
}
