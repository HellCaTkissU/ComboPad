import SwiftUI

/// Знакомство при первом запуске: приветствие и четыре коротких экрана.
struct OnboardingView: View {
    let onFinish: () -> Void
    @EnvironmentObject private var settings: AppSettings
    @State private var page = 0

    private struct Page {
        let icon: String
        let title: String
        let lines: [String]
    }

    private var pages: [Page] { [
        Page(icon: "cable.connector", title: tr("Подключение", "Connecting"), lines: [
            tr("Установи ComboPad на компьютер с Windows и запусти — откроется его окно.", "Install ComboPad on your Windows PC and run it — its window will open."),
            tr("Кабелем: подключи iPad к ПК. Если iPad спросит «Доверять этому компьютеру?» — нажми «Доверять».", "With a cable: connect the iPad to the PC. If the iPad asks “Trust This Computer?”, tap Trust."),
            tr("Без кабеля: нажми «Подключить ПК по Wi-Fi» и подтверди одинаковый код на iPad и на ПК.", "Without a cable: tap “Connect the PC over Wi-Fi” and confirm the same code on the iPad and the PC."),
            tr("Один раз привязал — дальше ПК сам находит iPad в сети Wi-Fi.", "Pair once — after that the PC finds the iPad on Wi-Fi by itself."),
        ]),
        Page(icon: "rectangle.on.rectangle", title: tr("Три режима", "Three modes"), lines: [
            tr("Монитор — iPad становится вторым экраном Windows: переносишь на него окна и рисуешь по ним.", "Monitor — the iPad becomes a second Windows screen: drag windows onto it and draw right on them."),
            tr("Зеркало — на iPad показывается экран ПК, рисуешь прямо по картинке.", "Mirror — the PC screen appears on the iPad and you draw right on the picture."),
            tr("Планшет — как Wacom: картинки на iPad нет, смотришь на монитор ПК, задержка минимальная.", "Tablet — like a Wacom: no picture on the iPad, you look at the PC monitor, lowest latency."),
        ]),
        Page(icon: "applepencil", title: "Apple Pencil Pro", lines: [
            tr("Нажим, наклон, вращение и наведение передаются в Windows.", "Pressure, tilt, rotation and hover are passed to Windows."),
            tr("Сжатие — радиальное меню: наведи ручку на пункт и отпусти.", "Squeeze opens the radial menu: point the pencil at an item and let go."),
            tr("Двойной тап — ластик ↔ кисть. Всё меняется в настройках.", "Double-tap switches eraser ↔ brush. All of this can be changed in Settings."),
        ]),
        Page(icon: "hand.tap", title: tr("Пальцы и кнопки", "Fingers and buttons"), lines: [
            tr("Ладонь можно класть на экран — пальцы не рисуют.", "You can rest your palm on the screen — fingers don't draw."),
            tr("Тап двумя пальцами — отмена, тремя — повтор. Двумя пальцами двигаешь и масштабируешь холст.", "A two-finger tap undoes, a three-finger tap redoes. Pan and zoom the canvas with two fingers."),
            tr("Сбоку — панель кнопок (Ctrl, Alt, Пробел…). Она сама меняется под Photoshop, Krita и Clip Studio.", "The side panel has buttons (Ctrl, Alt, Space…). It adapts to Photoshop, Krita and Clip Studio by itself."),
            tr("В режиме «Монитор» тап четырьмя пальцами показывает и прячет панели.", "In Monitor mode, a four-finger tap shows and hides the panels."),
        ]),
    ] }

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
                    Text(page == 0 ? tr("Начать знакомство", "Take the tour") : page < count - 1 ? tr("Дальше", "Next") : tr("Готово", "Done"))
                        .frame(width: 300)
                }
                .buttonStyle(BrandButtonStyle())
                .padding(.bottom, 36)
            }

            if page < count - 1 {
                Button(tr("Пропустить", "Skip")) { onFinish() }
                    .font(.system(size: 16, weight: .medium))
                    .foregroundStyle(Brand.muted)
                    .padding(.horizontal, 28)
                    .padding(.top, 22)
            }

            languageSwitch
                .padding(.leading, 28)
                .padding(.top, 16)
                .frame(maxWidth: .infinity, maxHeight: .infinity, alignment: .topLeading)
        }
        .preferredColorScheme(.dark)
    }

    /// Русский / English сразу на экране знакомства — не нужно искать в настройках.
    private var languageSwitch: some View {
        Picker("Язык · Language", selection: Binding(
            get: { L10n.english ? AppLanguage.en : AppLanguage.ru },
            set: { settings.language = $0 }
        )) {
            Text("Русский").tag(AppLanguage.ru)
            Text("English").tag(AppLanguage.en)
        }
        .pickerStyle(.segmented)
        .frame(width: 220)
    }

    private var welcome: some View {
        VStack(spacing: 22) {
            BrandLogo(size: 132)
            Text("ComboPad")
                .font(.system(size: 44, weight: .bold))
                .foregroundStyle(Brand.text)
            Text(tr("iPad и Apple Pencil Pro — графический планшет\nи второй монитор для Windows", "iPad and Apple Pencil Pro — a drawing tablet\nand a second monitor for Windows"))
                .font(.system(size: 20))
                .foregroundStyle(Brand.muted)
                .multilineTextAlignment(.center)
            HStack(spacing: 12) {
                chip("pencil.tip", tr("Нажим и наклон", "Pressure and tilt"))
                chip("rectangle.on.rectangle", tr("Второй монитор", "Second monitor"))
                chip("wifi", tr("Кабель или Wi-Fi", "Cable or Wi-Fi"))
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
