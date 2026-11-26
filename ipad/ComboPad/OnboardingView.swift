import SwiftUI

/// Знакомство при первом запуске: приветствие и четыре коротких экрана.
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
            "Установи ComboPad на компьютер с Windows и запусти — откроется его окно.",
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

    private var count: Int { pages.count + 1 }  // + приветствие

    var body: some View {
        ZStack(alignment: .topTrailing) {
            BrandBackground()

            VStack(spacing: 26) {
                TabView(selection: $page) {
                    welcome.tag(0)
                    ForEach(0..<pages.count, id: \.self) { i in
                        pageView(pages[i]).tag(i + 1)
                    }
                }
                .tabViewStyle(.page(indexDisplayMode: .never))

                HStack(spacing: 8) {
                    ForEach(0..<count, id: \.self) { i in
                        Capsule()
                            .fill(i == page ? Brand.accent : Color.white.opacity(0.2))
                            .frame(width: i == page ? 26 : 8, height: 8)
                    }
                }
                .animation(.easeOut(duration: 0.2), value: page)

                Button {
                    if page < count - 1 {
                        withAnimation { page += 1 }
                    } else {
                        onFinish()
                    }
                } label: {
                    Text(page == 0 ? "Начать знакомство" : page < count - 1 ? "Дальше" : "Готово")
                        .frame(width: 300)
                }
                .buttonStyle(BrandButtonStyle())
                .padding(.bottom, 36)
            }

            if page < count - 1 {
                Button("Пропустить") { onFinish() }
                    .font(.system(size: 16, weight: .medium))
                    .foregroundStyle(Brand.muted)
                    .padding(.horizontal, 28)
                    .padding(.top, 22)
            }
        }
        .preferredColorScheme(.dark)
    }

    private var welcome: some View {
        VStack(spacing: 22) {
            BrandLogo(size: 132)
            Text("ComboPad")
                .font(.system(size: 44, weight: .bold))
                .foregroundStyle(Brand.text)
            Text("iPad и Apple Pencil Pro — графический планшет\nи второй монитор для Windows")
                .font(.system(size: 20))
                .foregroundStyle(Brand.muted)
                .multilineTextAlignment(.center)
            HStack(spacing: 12) {
                chip("pencil.tip", "Нажим и наклон")
                chip("rectangle.on.rectangle", "Второй монитор")
                chip("wifi", "Кабель или Wi-Fi")
            }
            .padding(.top, 6)
        }
        .padding(40)
    }

    private func chip(_ icon: String, _ text: String) -> some View {
        Label(text, systemImage: icon)
            .font(.system(size: 15, weight: .semibold))
            .foregroundStyle(Brand.accent)
            .padding(.horizontal, 14)
            .padding(.vertical, 9)
            .background(Brand.accent.opacity(0.12), in: Capsule())
    }

    private func pageView(_ p: Page) -> some View {
        VStack(alignment: .leading, spacing: 22) {
            HStack(spacing: 18) {
                Image(systemName: p.icon)
                    .font(.system(size: 34, weight: .semibold))
                    .foregroundStyle(.white)
                    .frame(width: 76, height: 76)
                    .background(Brand.gradient, in: RoundedRectangle(cornerRadius: 22, style: .continuous))
                    .shadow(color: Brand.accentDeep.opacity(0.5), radius: 16, y: 6)
                Text(p.title)
                    .font(.system(size: 32, weight: .bold))
                    .foregroundStyle(Brand.text)
            }
            VStack(alignment: .leading, spacing: 16) {
                ForEach(p.lines, id: \.self) { line in
                    HStack(alignment: .top, spacing: 12) {
                        Image(systemName: "checkmark")
                            .font(.system(size: 12, weight: .bold))
                            .foregroundStyle(Brand.accent)
                            .frame(width: 22, height: 22)
                            .background(Brand.accent.opacity(0.14), in: Circle())
                            .padding(.top, 1)
                        Text(line)
                            .font(.system(size: 18))
                            .foregroundStyle(Brand.text.opacity(0.9))
                            .fixedSize(horizontal: false, vertical: true)
                    }
                }
            }
        }
        .frame(maxWidth: 620, alignment: .leading)
        .brandCard(padding: 36, radius: 30)
        .padding(40)
    }
}
