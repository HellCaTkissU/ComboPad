import SwiftUI

/// Оформление ComboPad — те же цвета, что в окне программы на Windows и в значке.
enum Brand {
    static let accent = Color(red: 0.133, green: 0.827, blue: 0.933)      // #22D3EE
    static let accentDeep = Color(red: 0.031, green: 0.569, blue: 0.698)  // #0891B2
    static let accentInk = Color(red: 0.016, green: 0.129, blue: 0.169)   // текст на бирюзовом
    static let indigo = Color(red: 0.118, green: 0.106, blue: 0.294)      // #1E1B4B
    static let night = Color(red: 0.039, green: 0.059, blue: 0.118)       // #0A0F1E
    static let card = Color(red: 0.067, green: 0.102, blue: 0.192)        // #111A31
    static let card2 = Color(red: 0.059, green: 0.090, blue: 0.188)       // #0F1730
    static let line = Color(red: 0.114, green: 0.161, blue: 0.271)        // #1D2945
    static let text = Color(red: 0.902, green: 0.922, blue: 0.961)        // #E6EBF5
    static let muted = Color(red: 0.584, green: 0.627, blue: 0.741)       // #95A0BD
    static let ok = Color(red: 0.290, green: 0.871, blue: 0.502)          // #4ADE80
    static let warn = Color(red: 0.984, green: 0.749, blue: 0.141)        // #FBBF24
    static let stroke = Color(red: 0.490, green: 0.827, blue: 0.988)      // #7DD3FC — штрих на значке

    static let gradient = LinearGradient(colors: [indigo, accentDeep], startPoint: .topLeading,
                                         endPoint: .bottomTrailing)
}

/// Фон экранов без картинки ПК: ночь с мягким бирюзовым свечением.
struct BrandBackground: View {
    var body: some View {
        ZStack {
            Brand.night
            RadialGradient(colors: [Brand.accentDeep.opacity(0.32), .clear], center: .topLeading, startRadius: 0,
                           endRadius: 760)
            RadialGradient(colors: [Brand.indigo.opacity(0.75), .clear], center: .bottomTrailing, startRadius: 0,
                           endRadius: 900)
        }
        .ignoresSafeArea()
    }
}

extension View {
    /// Карточка: тёмная, со скруглением, тонкой рамкой и тенью.
    func brandCard(padding: CGFloat = 28, radius: CGFloat = 26) -> some View {
        self
            .padding(padding)
            .background(Brand.card.opacity(0.94), in: RoundedRectangle(cornerRadius: radius, style: .continuous))
            .overlay(RoundedRectangle(cornerRadius: radius, style: .continuous).strokeBorder(Brand.line, lineWidth: 1))
            .shadow(color: .black.opacity(0.35), radius: 30, y: 14)
    }
}

/// Кнопки: главная — бирюзовая капсула, остальные — прозрачные с рамкой.
struct BrandButtonStyle: ButtonStyle {
    var prominent = true
    var wide = false

    func makeBody(configuration: Configuration) -> some View {
        configuration.label
            .font(.system(size: 17, weight: .semibold))
            .foregroundStyle(prominent ? Brand.accentInk : Brand.text)
            .padding(.horizontal, 22)
            .frame(maxWidth: wide ? .infinity : nil, minHeight: 50)
            .background(prominent ? AnyShapeStyle(Brand.accent) : AnyShapeStyle(Color.white.opacity(0.07)),
                        in: Capsule())
            .overlay(Capsule().strokeBorder(prominent ? Color.clear : Brand.line, lineWidth: 1))
            .opacity(configuration.isPressed ? 0.82 : 1)
            .scaleEffect(configuration.isPressed ? 0.98 : 1)
            .animation(.easeOut(duration: 0.12), value: configuration.isPressed)
    }
}

/// Логотип ComboPad (как значок приложения), нарисован векторно — чёткий в любом размере.
struct BrandLogo: View {
    var size: CGFloat = 64

    var body: some View {
        Canvas { ctx, sz in
            let s = sz.width / 64
            func p(_ x: CGFloat, _ y: CGFloat) -> CGPoint { CGPoint(x: x * s, y: y * s) }
            ctx.fill(Path(roundedRect: CGRect(origin: .zero, size: sz), cornerRadius: 14.4 * s, style: .continuous),
                     with: .linearGradient(Gradient(colors: [Brand.indigo, Brand.accentDeep]), startPoint: .zero,
                                           endPoint: CGPoint(x: sz.width, y: sz.height)))
            let tablet = Path(roundedRect: CGRect(x: 10.2 * s, y: 16.6 * s, width: 43.5 * s, height: 34.6 * s),
                              cornerRadius: 3.8 * s)
            ctx.fill(tablet, with: .color(Color(red: 0.067, green: 0.094, blue: 0.153).opacity(0.9)))
            ctx.stroke(tablet, with: .color(.white.opacity(0.9)), lineWidth: 1.1 * s)
            var wave = Path()
            wave.move(to: p(15.4, 39.4))
            wave.addCurve(to: p(23.6, 34.6), control1: p(18.2, 36.4), control2: p(20.6, 34.6))
            wave.addCurve(to: p(32, 39.2), control1: p(26.6, 34.6), control2: p(29, 36.6))
            wave.addCurve(to: p(36.2, 41.9), control1: p(35, 41.8), control2: p(34.6, 41.7))
            ctx.stroke(wave, with: .color(Brand.stroke), style: StrokeStyle(lineWidth: 1.7 * s, lineCap: .round))
            var pen = Path()
            pen.move(to: p(38.4, 38.4))
            pen.addLine(to: p(55, 12.8))
            ctx.stroke(pen, with: .color(.white), style: StrokeStyle(lineWidth: 5.8 * s, lineCap: .round))
            var tip = Path()
            tip.move(to: p(36.3, 41.8))
            tip.addLine(to: p(38.4, 38.4))
            ctx.stroke(tip, with: .color(.white), style: StrokeStyle(lineWidth: 2.3 * s, lineCap: .round))
        }
        .frame(width: size, height: size)
        .shadow(color: Brand.accentDeep.opacity(0.45), radius: size * 0.18, y: size * 0.06)
        .accessibilityHidden(true)
    }
}

/// Значок в скруглённой плитке (для заголовков карточек).
struct BrandIcon: View {
    let systemName: String
    var size: CGFloat = 46
    var tint: Color = Brand.accent

    var body: some View {
        Image(systemName: systemName)
            .font(.system(size: size * 0.45, weight: .semibold))
            .foregroundStyle(tint)
            .frame(width: size, height: size)
            .background(tint.opacity(0.13), in: RoundedRectangle(cornerRadius: size * 0.28, style: .continuous))
    }
}

/// Шестизначный код в ячейках — как в окне ComboPad на ПК.
struct CodeDigits: View {
    let code: String
    var cell: CGFloat = 56

    var body: some View {
        let digits = Array(code.filter(\.isNumber))
        HStack(spacing: cell * 0.14) {
            ForEach(Array(digits.enumerated()), id: \.offset) { i, d in
                if i == 3 { Spacer().frame(width: cell * 0.2) }
                Text(String(d))
                    .font(.system(size: cell * 0.62, weight: .bold, design: .rounded))
                    .monospacedDigit()
                    .foregroundStyle(Brand.text)
                    .frame(width: cell, height: cell * 1.25)
                    .background(Brand.card2, in: RoundedRectangle(cornerRadius: cell * 0.24, style: .continuous))
                    .overlay(RoundedRectangle(cornerRadius: cell * 0.24, style: .continuous)
                        .strokeBorder(Brand.line, lineWidth: 1))
            }
        }
        .accessibilityElement(children: .ignore)
        .accessibilityLabel(tr("Код \(code)", "Code \(code)"))
    }
}

/// Снимки экранов в симуляторе (GitHub Actions): запуск с аргументами «-ComboPadScreen имя».
/// Сеть в этом режиме не запускается, состояние — показное.
enum DemoScreen {
    static let name: String? = UserDefaults.standard.string(forKey: "ComboPadScreen")
}
