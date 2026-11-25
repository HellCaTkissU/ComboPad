import SwiftUI

/// Знакомство при первом запуске: четыре коротких экрана.
struct OnboardingView: View {
    let onFinish: () -> Void
    @State private var page = 0

    private struct Page {
        let icon: String
        let title: String
        let lines: [String]
    }

    private let pages: [Page] = [
        Page(icon: "cable.connector", title: "Подключение", lines: [
            "Запусти ComboPad на ПК — у часов появится значок с пером.",
            "Кабелем: подключи iPad к ПК. Если iPad спросит «Доверять этому компьютеру?» — нажми «Доверять».",
            "Без кабеля: нажми «Подключить ПК по Wi-Fi» и подтверди одинаковый код на iPad и на ПК.",
            "Один раз привязал — дальше ПК сам находит iPad в сети Wi-Fi.",
        ]),
        Page(icon: "rectangle.on.rectangle", title: "Три режима", lines: [
            "Монитор — iPad становится вторым экраном Windows: переносишь на него окна и рисуешь по ним.",
            "Зеркало — на iPad показывается экран ПК, рисуешь прямо по картинке.",
            "Планшет — как Wacom: картинки на iPad нет, смотришь на монитор ПК, задержка минимальная.",
        ]),
        Page(icon: "applepencil", title: "Apple Pencil Pro", lines: [
            "Нажим, наклон, вращение и наведение передаются в Windows.",
            "Сжатие — радиальное меню: наведи ручку на пункт и отпусти.",
            "Двойной тап — ластик ↔ кисть. Всё меняется в настройках.",
        ]),
        Page(icon: "hand.tap", title: "Пальцы и кнопки", lines: [
            "Ладонь можно класть на экран — пальцы не рисуют.",
            "Тап двумя пальцами — отмена, тремя — повтор. Двумя пальцами двигаешь и масштабируешь холст.",
            "Сбоку — панель кнопок (Ctrl, Alt, Пробел…). Она сама меняется под Photoshop, Krita и Clip Studio.",
            "В режиме «Монитор» тап четырьмя пальцами показывает и прячет панели.",
        ]),
    ]

    var body: some View {
        VStack(spacing: 24) {
            TabView(selection: $page) {
                ForEach(0..<pages.count, id: \.self) { i in
                    pageView(pages[i]).tag(i)
                }
            }
            .tabViewStyle(.page(indexDisplayMode: .always))

            Button {
                if page < pages.count - 1 {
                    withAnimation { page += 1 }
                } else {
                    onFinish()
                }
            } label: {
                Text(page < pages.count - 1 ? "Дальше" : "Начать")
                    .font(.system(size: 18, weight: .semibold))
                    .frame(maxWidth: 320)
                    .padding(.vertical, 14)
            }
            .buttonStyle(.borderedProminent)
            .padding(.bottom, 32)
        }
        .background(Color.black.ignoresSafeArea())
        .preferredColorScheme(.dark)
    }

    private func pageView(_ p: Page) -> some View {
        VStack(spacing: 22) {
            Image(systemName: p.icon)
                .font(.system(size: 64, weight: .light))
                .foregroundStyle(Color.accentColor)
            Text(p.title)
                .font(.system(size: 30, weight: .bold))
                .foregroundStyle(Color.white)
            VStack(alignment: .leading, spacing: 14) {
                ForEach(p.lines, id: \.self) { line in
                    HStack(alignment: .top, spacing: 10) {
                        Circle()
                            .fill(Color.accentColor)
                            .frame(width: 7, height: 7)
                            .padding(.top, 8)
                        Text(line)
                            .font(.system(size: 18))
                            .foregroundStyle(Color.white.opacity(0.85))
                            .fixedSize(horizontal: false, vertical: true)
                    }
                }
            }
            .frame(maxWidth: 560)
        }
        .padding(40)
    }
}
