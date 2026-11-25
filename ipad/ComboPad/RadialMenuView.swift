import UIKit

/// Радиальное меню вокруг кончика Pencil: до 8 секторов с действиями профиля.
/// Выбор — наведением ручки на сектор (и отпусканием сжатия) или касанием сектора.
final class RadialMenuView: UIView {
    static let inner: CGFloat = 40
    static let outer: CGFloat = 145

    let items: [KeyAction]
    private(set) var highlighted: Int?
    private var sectorLayers: [CAShapeLayer] = []
    private let normalColor = UIColor(white: 0.13, alpha: 0.94).cgColor
    private let activeColor = UIColor.systemBlue.cgColor

    init(items: [KeyAction], center: CGPoint) {
        self.items = Array(items.prefix(8))
        let size = RadialMenuView.outer * 2 + 8
        super.init(frame: CGRect(x: center.x - size / 2, y: center.y - size / 2, width: size, height: size))
        isUserInteractionEnabled = false
        backgroundColor = .clear
        build()
        alpha = 0
        transform = CGAffineTransform(scaleX: 0.7, y: 0.7)
        UIView.animate(withDuration: 0.14) {
            self.alpha = 1
            self.transform = .identity
        }
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) не используется")
    }

    private func build() {
        guard !items.isEmpty else { return }
        let c = CGPoint(x: bounds.midX, y: bounds.midY)
        let step = 2 * CGFloat.pi / CGFloat(items.count)
        let gap: CGFloat = 0.025
        for i in 0..<items.count {
            let start = -CGFloat.pi / 2 + CGFloat(i) * step - step / 2
            let end = start + step
            let path = UIBezierPath()
            path.addArc(withCenter: c, radius: RadialMenuView.outer, startAngle: start + gap, endAngle: end - gap,
                        clockwise: true)
            path.addArc(withCenter: c, radius: RadialMenuView.inner, startAngle: end - gap, endAngle: start + gap,
                        clockwise: false)
            path.close()
            let sector = CAShapeLayer()
            sector.path = path.cgPath
            sector.fillColor = normalColor
            sector.strokeColor = UIColor(white: 1, alpha: 0.12).cgColor
            sector.lineWidth = 1
            layer.addSublayer(sector)
            sectorLayers.append(sector)

            let mid = start + step / 2
            let r = (RadialMenuView.inner + RadialMenuView.outer) / 2
            let label = UILabel()
            label.text = items[i].title
            label.font = .systemFont(ofSize: 14, weight: .semibold)
            label.textColor = .white
            label.textAlignment = .center
            label.numberOfLines = 2
            label.adjustsFontSizeToFitWidth = true
            label.minimumScaleFactor = 0.7
            label.frame = CGRect(x: 0, y: 0, width: 86, height: 40)
            label.center = CGPoint(x: c.x + cos(mid) * r, y: c.y + sin(mid) * r)
            addSubview(label)
        }
        let dot = CAShapeLayer()
        dot.path = UIBezierPath(ovalIn: CGRect(x: c.x - 5, y: c.y - 5, width: 10, height: 10)).cgPath
        dot.fillColor = UIColor(white: 1, alpha: 0.7).cgColor
        layer.addSublayer(dot)
    }

    /// Сектор под точкой (координаты родителя) или nil — в центре и далеко снаружи.
    func item(atParentPoint p: CGPoint) -> Int? {
        guard !items.isEmpty, let parent = superview else { return nil }
        let local = convert(p, from: parent)
        let dx = local.x - bounds.midX
        let dy = local.y - bounds.midY
        let dist = (dx * dx + dy * dy).squareRoot()
        guard dist >= RadialMenuView.inner * 0.7, dist <= RadialMenuView.outer + 40 else { return nil }
        let step = 2 * CGFloat.pi / CGFloat(items.count)
        var angle = atan2(dy, dx) + CGFloat.pi / 2 + step / 2  // 0 — верхний сектор
        while angle < 0 { angle += 2 * CGFloat.pi }
        while angle >= 2 * CGFloat.pi { angle -= 2 * CGFloat.pi }
        return min(Int(angle / step), items.count - 1)
    }

    /// Подсветить сектор под точкой. true — подсветка сменилась на новый сектор.
    @discardableResult
    func highlight(atParentPoint p: CGPoint) -> Bool {
        let index = item(atParentPoint: p)
        guard index != highlighted else { return false }
        highlighted = index
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        for (i, sector) in sectorLayers.enumerated() {
            sector.fillColor = i == index ? activeColor : normalColor
        }
        CATransaction.commit()
        return index != nil
    }

    func dismiss() {
        UIView.animate(withDuration: 0.12, animations: { self.alpha = 0 }, completion: { _ in
            self.removeFromSuperview()
        })
    }
}
