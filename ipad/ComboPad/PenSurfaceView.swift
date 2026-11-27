import AVFoundation
import QuartzCore
import SwiftUI
import UIKit

/// Поверхность для Apple Pencil Pro. Перо управляет областью на ПК.
/// Пальцы не рисуют (ладонь на экране ничего не испортит): они дают жесты или касания Windows.
/// В режимах «Зеркало» и «Монитор» в этой же области показывается экран ПК — перо попадает
/// ровно туда, что видно.
final class PenSurfaceView: UIView, UIPencilInteractionDelegate, CursorSink {
    private let link = PCLink.shared
    private let settings = AppSettings.shared
    private let penState = PenState.shared
    private let profiles = ProfileStore.shared

    // Конфигурация
    private var targetDisplay: PCLink.TargetDisplay?
    private var keepAspect = true
    private var connected = false
    private var mode: WorkMode = .tablet
    private var panelSide: PanelSide = .left
    private var fingerMode: FingerMode = .gestures

    // Слои (снизу вверх)
    private let areaLayer = CAShapeLayer()
    private let videoLayer = AVSampleBufferDisplayLayer()
    private let inkLayer = CAShapeLayer()
    private let cursorLayer = CALayer()
    private let dotLayer = CALayer()
    private let nameLabel = UILabel()
    private var lastViewport = CGSize.zero
    private var lastScreen = CGSize.zero

    // Курсор ПК (размеры — в пикселях монитора ПК)
    private var cursorSize = CGSize.zero
    private var cursorHot = CGPoint.zero
    private var pcCursor = CGPoint.zero  // 0..1 внутри области
    private var pcCursorVisible = false

    /// Прямоугольник на экране iPad, соответствующий области на ПК.
    private(set) var activeRect: CGRect = .zero

    // Pencil
    private var pencilTouch: UITouch?
    private var isPenDown = false
    private var isHovering = false
    private var lastPoint: CGPoint?
    private var lastHover: PenSample?
    private var barrelHeld = false
    private var activeHold: PencilAction?
    private var hoverExitWork: DispatchWorkItem?
    private lazy var canvasFeedback = UICanvasFeedbackGenerator(view: self)

    // Радиальное меню
    private var radialMenu: RadialMenuView?
    private var radialTouch: UITouch?        // касание Pencil, которым выбрали пункт меню (на ПК не уходит)
    private var squeezeClosedMenu = false

    // Пальцы
    private struct Finger {
        var id: UInt32
        var start: CGPoint
        var point: CGPoint
        var announced: Bool  // ПК уже знает об этом касании
    }
    private var fingers: [ObjectIdentifier: Finger] = [:]
    private var nextFingerId: UInt32 = 1
    private var forwardingFingers = false
    private var tapRecognizers: [UITapGestureRecognizer] = []

    // «Мгновенный штрих»
    private struct InkPoint {
        var point: CGPoint
        var time: CFTimeInterval
    }
    private var inkActive: [InkPoint] = []
    private var inkFading: [[InkPoint]] = []
    private var inkLink: CADisplayLink?

    override init(frame: CGRect) {
        super.init(frame: frame)
        backgroundColor = UIColor(red: 0.039, green: 0.059, blue: 0.118, alpha: 1)  // Brand.night
        isMultipleTouchEnabled = true

        areaLayer.fillColor = UIColor(red: 0.059, green: 0.090, blue: 0.188, alpha: 1).cgColor  // Brand.card2
        areaLayer.strokeColor = UIColor(red: 0.157, green: 0.212, blue: 0.337, alpha: 1).cgColor  // рамка области
        areaLayer.lineWidth = 1.5
        layer.addSublayer(areaLayer)

        // Видео растягивается ровно на рабочую область (её пропорции уже совпадают с монитором).
        videoLayer.videoGravity = .resize
        videoLayer.backgroundColor = UIColor.black.cgColor
        videoLayer.isHidden = true
        layer.addSublayer(videoLayer)
        VideoPipe.shared.attach(videoLayer.sampleBufferRenderer)

        inkLayer.fillColor = nil
        inkLayer.strokeColor = UIColor.systemCyan.withAlphaComponent(0.85).cgColor
        inkLayer.lineWidth = 2.5
        inkLayer.lineCap = .round
        inkLayer.lineJoin = .round
        layer.addSublayer(inkLayer)

        cursorLayer.anchorPoint = .zero
        cursorLayer.contentsGravity = .resize
        cursorLayer.isHidden = true
        layer.addSublayer(cursorLayer)

        dotLayer.isHidden = true
        layer.addSublayer(dotLayer)

        nameLabel.font = .systemFont(ofSize: 13, weight: .medium)
        nameLabel.textColor = UIColor(red: 0.584, green: 0.627, blue: 0.741, alpha: 0.8)  // Brand.muted
        addSubview(nameLabel)

        link.cursorSink = self

        // Наведение Pencil над экраном (без касания).
        let hover = UIHoverGestureRecognizer(target: self, action: #selector(onHover(_:)))
        addGestureRecognizer(hover)

        // Двойной тап и сжатие Pencil Pro.
        let pencil = UIPencilInteraction()
        pencil.delegate = self
        addInteraction(pencil)

        // Тапы пальцами: два — отмена, три — повтор, четыре — показать/скрыть панель.
        let fingersOnly = [NSNumber(value: UITouch.TouchType.direct.rawValue)]
        let fourTap = UITapGestureRecognizer(target: self, action: #selector(onFourFingerTap))
        fourTap.numberOfTouchesRequired = 4
        fourTap.allowedTouchTypes = fingersOnly
        fourTap.cancelsTouchesInView = false
        let threeTap = UITapGestureRecognizer(target: self, action: #selector(onThreeFingerTap))
        threeTap.numberOfTouchesRequired = 3
        threeTap.allowedTouchTypes = fingersOnly
        threeTap.cancelsTouchesInView = false
        threeTap.require(toFail: fourTap)
        let twoTap = UITapGestureRecognizer(target: self, action: #selector(onTwoFingerTap))
        twoTap.numberOfTouchesRequired = 2
        twoTap.allowedTouchTypes = fingersOnly
        twoTap.cancelsTouchesInView = false
        twoTap.require(toFail: threeTap)
        addGestureRecognizer(twoTap)
        addGestureRecognizer(threeTap)
        addGestureRecognizer(fourTap)
        tapRecognizers = [twoTap, threeTap]
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) не используется")
    }

    func configure(target: PCLink.TargetDisplay?, keepAspect: Bool, connected: Bool, mode: WorkMode,
                   panelSide: PanelSide, fingerMode: FingerMode) {
        let modeChanged = mode != self.mode || connected != self.connected
        guard target != targetDisplay || keepAspect != self.keepAspect || modeChanged
            || panelSide != self.panelSide || fingerMode != self.fingerMode else { return }
        if fingerMode != self.fingerMode || !connected { liftAllFingers() }
        targetDisplay = target
        self.keepAspect = keepAspect
        self.connected = connected
        self.mode = mode
        self.panelSide = panelSide
        self.fingerMode = fingerMode
        for r in tapRecognizers { r.isEnabled = fingerMode == .gestures }
        if mode.hasVideo { dotLayer.isHidden = true }  // с видео вместо точки — курсор ПК
        if modeChanged {
            closeRadialMenu()
            clearInk()
        }
        setNeedsLayout()
    }

    // MARK: - Разметка

    override func layoutSubviews() {
        super.layoutSubviews()
        // «Монитор» занимает весь экран iPad. В остальных режимах сверху — место под строку состояния,
        // сбоку — под панель кнопок, чтобы они не попадали в рабочую область.
        var available = bounds
        if mode != .monitor {
            var insets = UIEdgeInsets(top: 64, left: 20, bottom: 20, right: 20)
            if panelSide == .left { insets.left += 96 }
            if panelSide == .right { insets.right += 96 }
            available = bounds.inset(by: insets)
        }
        var rect = available
        if keepAspect, let t = targetDisplay, t.width > 0, t.height > 0, available.height > 0 {
            let aspect = t.aspect
            if available.width / available.height > aspect {
                let w = available.height * aspect
                rect = CGRect(x: available.midX - w / 2, y: available.minY, width: w, height: available.height)
            } else {
                let h = available.width / aspect
                rect = CGRect(x: available.minX, y: available.midY - h / 2, width: available.width, height: h)
            }
        }
        activeRect = rect

        let video = mode.hasVideo && connected
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        areaLayer.path = UIBezierPath(roundedRect: rect, cornerRadius: mode == .monitor ? 0 : 14).cgPath
        areaLayer.opacity = mode == .monitor ? 0 : (connected ? 1 : 0.35)
        videoLayer.frame = rect
        videoLayer.isHidden = !video
        inkLayer.frame = bounds
        CATransaction.commit()
        updateCursorLayer()

        nameLabel.text = connected && !video ? targetDisplay.map { L10n.fromPC($0.name) } : nil
        nameLabel.sizeToFit()
        nameLabel.frame.origin = CGPoint(x: rect.minX + 14, y: rect.maxY - nameLabel.bounds.height - 10)

        // ПК подгоняет размер видео под область в пикселях — без лишнего масштабирования.
        let scale = traitCollection.displayScale > 0 ? traitCollection.displayScale : 2
        let viewport = CGSize(width: (rect.width * scale).rounded(), height: (rect.height * scale).rounded())
        if viewport != lastViewport && viewport.width > 0 && viewport.height > 0 {
            lastViewport = viewport
            link.setVideoViewport(width: Int(viewport.width), height: Int(viewport.height))
        }
        // Весь экран iPad в пикселях — такого размера ПК делает второй монитор (с учётом поворота iPad).
        let screen = CGSize(width: (bounds.width * scale).rounded(), height: (bounds.height * scale).rounded())
        if screen != lastScreen && screen.width > 0 && screen.height > 0 {
            lastScreen = screen
            link.setScreenSize(width: Int(screen.width), height: Int(screen.height))
        }
    }

    // MARK: - Курсор ПК (режимы с видео)

    func cursorShapeChanged(_ image: CGImage?, width: Int, height: Int, hotX: Int, hotY: Int) {
        cursorLayer.contents = image
        cursorSize = CGSize(width: width, height: height)
        cursorHot = CGPoint(x: hotX, y: hotY)
        updateCursorLayer()
    }

    func cursorMoved(x: Float, y: Float, visible: Bool) {
        pcCursor = CGPoint(x: CGFloat(x), y: CGFloat(y))
        pcCursorVisible = visible
        updateCursorLayer()
    }

    /// Курсор рисуется поверх видео. Пока Pencil над экраном или касается его, курсор
    /// ставится по месту ручки на iPad — мгновенно, без ожидания кадра с ПК.
    private func updateCursorLayer() {
        let show = mode.hasVideo && connected && pcCursorVisible && cursorLayer.contents != nil
            && cursorSize.width > 0 && activeRect.width > 1
        guard show else {
            if !cursorLayer.isHidden { cursorLayer.isHidden = true }
            return
        }
        let point: CGPoint
        if isHovering || isPenDown, let local = lastPoint {
            point = local
        } else {
            point = CGPoint(x: activeRect.minX + pcCursor.x * activeRect.width,
                            y: activeRect.minY + pcCursor.y * activeRect.height)
        }
        let pcWidth = CGFloat(targetDisplay?.width ?? Int(activeRect.width))
        let k = activeRect.width / max(pcWidth, 1)  // пикселей ПК -> точек iPad
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        cursorLayer.isHidden = false
        cursorLayer.frame = CGRect(x: point.x - cursorHot.x * k, y: point.y - cursorHot.y * k,
                                   width: cursorSize.width * k, height: cursorSize.height * k)
        CATransaction.commit()
    }

    // MARK: - Касания: Pencil и пальцы

    override func touchesBegan(_ touches: Set<UITouch>, with event: UIEvent?) {
        var newFingers: [UITouch] = []
        for t in touches {
            if t.type == .pencil {
                pencilBegan(t)
            } else if t.type == .direct {
                newFingers.append(t)
            }
        }
        if !newFingers.isEmpty { fingersBegan(newFingers) }
    }

    override func touchesMoved(_ touches: Set<UITouch>, with event: UIEvent?) {
        var moved: [UITouch] = []
        for t in touches {
            if t.type == .pencil {
                pencilMoved(t, event: event)
            } else if t.type == .direct {
                moved.append(t)
            }
        }
        if !moved.isEmpty { fingersMoved(moved) }
    }

    override func touchesEnded(_ touches: Set<UITouch>, with event: UIEvent?) {
        var ended: [UITouch] = []
        for t in touches {
            if t.type == .pencil {
                pencilEnded(t, cancelled: false)
            } else if t.type == .direct {
                ended.append(t)
            }
        }
        if !ended.isEmpty { fingersEnded(ended, cancelled: false) }
    }

    override func touchesCancelled(_ touches: Set<UITouch>, with event: UIEvent?) {
        var ended: [UITouch] = []
        for t in touches {
            if t.type == .pencil {
                pencilEnded(t, cancelled: true)
            } else if t.type == .direct {
                ended.append(t)
            }
        }
        if !ended.isEmpty { fingersEnded(ended, cancelled: true) }
    }

    // MARK: Pencil

    private func pencilBegan(_ t: UITouch) {
        guard pencilTouch == nil, radialTouch == nil else { return }
        // Открыто радиальное меню — касание выбирает пункт и на ПК не уходит.
        if let menu = radialMenu {
            let p = t.location(in: self)
            if let index = menu.item(atParentPoint: p) {
                performItem(menu.items[index], at: p)
            }
            closeRadialMenu()
            radialTouch = t
            return
        }
        pencilTouch = t
        isPenDown = true
        cancelHoverExit()
        send(sample(from: t, phase: .down))
        let p = t.location(in: self)
        showDot(at: p, down: true)
        inkBegin(p)
    }

    private func pencilMoved(_ t: UITouch, event: UIEvent?) {
        guard let current = pencilTouch, current === t else { return }
        // Pencil присылает точки до 240 раз в секунду — отправляем все промежуточные.
        let all = event?.coalescedTouches(for: t) ?? [t]
        for c in all {
            send(sample(from: c, phase: .move))
            inkAdd(c.location(in: self))
        }
        showDot(at: t.location(in: self), down: true)
    }

    private func pencilEnded(_ t: UITouch, cancelled: Bool) {
        if let r = radialTouch, r === t {
            radialTouch = nil
            return
        }
        guard let current = pencilTouch, current === t else { return }
        let s = sample(from: t, phase: cancelled ? .cancel : .up)
        send(s)
        inkEnd()
        pencilTouch = nil
        isPenDown = false
        var h = s
        h.phase = .hover
        h.pressure = 0
        lastHover = h
        isHovering = true
        showDot(at: t.location(in: self), down: false)
        // Обычно дальше идут события наведения. Если их нет (ручку убрали) — выводим перо из зоны.
        scheduleHoverExit(after: 0.35)
    }

    private func sample(from t: UITouch, phase: PenPhase) -> PenSample {
        let p = t.preciseLocation(in: self)
        let (x, y) = normalized(p)
        let pressure: Float
        if phase == .down || phase == .move {
            pressure = settings.pressure(force: t.force, maxForce: t.maximumPossibleForce)
        } else {
            pressure = 0
        }
        return PenSample(phase: phase, buttons: buttons, x: x, y: y, pressure: pressure,
                         altitude: Float(t.altitudeAngle),
                         azimuth: Float(t.azimuthAngle(in: self)),
                         roll: Float(t.rollAngle),
                         hoverZ: 0)
    }

    // MARK: Пальцы

    private func fingersBegan(_ touches: [UITouch]) {
        guard fingerMode != .off, connected else { return }
        for t in touches where t.majorRadius <= 40 {  // крупное пятно — ладонь, её не считаем
            let p = t.location(in: self)
            fingers[ObjectIdentifier(t)] = Finger(id: nextFingerId, start: p, point: p, announced: false)
            nextFingerId &+= 1
        }
        if fingerMode == .touch || forwardingFingers { flushFingers(ended: [], cancelled: false) }
    }

    private func fingersMoved(_ touches: [UITouch]) {
        guard fingerMode != .off, !fingers.isEmpty else { return }
        for t in touches {
            let key = ObjectIdentifier(t)
            if var f = fingers[key] {
                f.point = t.location(in: self)
                fingers[key] = f
            }
        }
        if fingerMode == .gestures && !forwardingFingers {
            // Жест начинается, когда двигаются хотя бы два пальца (лежащая ладонь не в счёт).
            let movedCount = fingers.values.filter { f in
                let dx = f.point.x - f.start.x
                let dy = f.point.y - f.start.y
                return dx * dx + dy * dy > 144
            }.count
            if fingers.count >= 2 && movedCount >= 2 { forwardingFingers = true }
        }
        if fingerMode == .touch || forwardingFingers { flushFingers(ended: [], cancelled: false) }
    }

    private func fingersEnded(_ touches: [UITouch], cancelled: Bool) {
        var ended: [Finger] = []
        for t in touches {
            if var f = fingers.removeValue(forKey: ObjectIdentifier(t)) {
                f.point = t.location(in: self)
                ended.append(f)
            }
        }
        if fingerMode == .touch || forwardingFingers { flushFingers(ended: ended, cancelled: cancelled) }
        if fingers.isEmpty { forwardingFingers = false }
    }

    /// Отправить на ПК все текущие касания одним «кадром» (так требует Windows).
    private func flushFingers(ended: [Finger], cancelled: Bool) {
        var contacts: [TouchContact] = []
        for (key, finger) in fingers {
            var f = finger
            let (x, y) = normalized(f.point)
            contacts.append(TouchContact(id: f.id, phase: f.announced ? .move : .down, x: x, y: y))
            if !f.announced {
                f.announced = true
                fingers[key] = f
            }
        }
        for f in ended where f.announced {
            let (x, y) = normalized(f.point)
            contacts.append(TouchContact(id: f.id, phase: cancelled ? .cancel : .up, x: x, y: y))
        }
        if !contacts.isEmpty { link.sendTouch(contacts) }
    }

    private func liftAllFingers() {
        let announced = fingers.values.filter { $0.announced }
        fingers.removeAll()
        forwardingFingers = false
        if !announced.isEmpty {
            link.sendTouch(announced.map { f in
                let (x, y) = normalized(f.point)
                return TouchContact(id: f.id, phase: .cancel, x: x, y: y)
            })
        }
    }

    // MARK: - Наведение

    @objc private func onHover(_ g: UIHoverGestureRecognizer) {
        guard !isPenDown else { return }
        switch g.state {
        case .began, .changed:
            cancelHoverExit()
            let p = g.location(in: self)
            if let menu = radialMenu, menu.highlight(atParentPoint: p), settings.haptics {
                canvasFeedback.alignmentOccurred(at: p)
            }
            let (x, y) = normalized(p)
            let s = PenSample(phase: .hover, buttons: buttons, x: x, y: y, pressure: 0,
                              altitude: Float(g.altitudeAngle),
                              azimuth: Float(g.azimuthAngle(in: self)),
                              roll: Float(g.rollAngle),
                              hoverZ: Float(g.zOffset))
            lastHover = s
            isHovering = true
            send(s)
            showDot(at: p, down: false)
        case .ended, .cancelled, .failed:
            scheduleHoverExit(after: 0.15)
        default:
            break
        }
    }

    private func scheduleHoverExit(after delay: TimeInterval) {
        hoverExitWork?.cancel()
        let work = DispatchWorkItem { [weak self] in
            guard let self = self, !self.isPenDown, self.isHovering else { return }
            var s = self.lastHover ?? PenSample(phase: .hoverExit, buttons: [], x: 0.5, y: 0.5, pressure: 0,
                                                altitude: .pi / 2, azimuth: 0, roll: 0, hoverZ: 1)
            s.phase = .hoverExit
            s.pressure = 0
            self.send(s)
            self.isHovering = false
            self.lastHover = nil
            self.dotLayer.isHidden = true
            self.updateCursorLayer()
        }
        hoverExitWork = work
        DispatchQueue.main.asyncAfter(deadline: .now() + delay, execute: work)
    }

    private func cancelHoverExit() {
        hoverExitWork?.cancel()
        hoverExitWork = nil
    }

    /// Повторно отправить состояние наведения (например, после переключения ластика),
    /// чтобы Windows сразу показала нужный курсор.
    private func resendHoverState() {
        guard !isPenDown, isHovering, var s = lastHover else { return }
        s.buttons = buttons
        lastHover = s
        send(s)
    }

    // MARK: - Двойной тап и сжатие Pencil Pro

    func pencilInteraction(_ interaction: UIPencilInteraction, didReceiveTap tap: UIPencilInteraction.Tap) {
        perform(settings.doubleTapAction, trigger: .tap)
    }

    func pencilInteraction(_ interaction: UIPencilInteraction,
                           didReceiveSqueeze squeeze: UIPencilInteraction.Squeeze) {
        let action = settings.squeezeAction
        switch squeeze.phase {
        case .began:
            if action == .radialMenu {
                // Повторное сжатие при открытом меню закрывает его.
                if radialMenu != nil {
                    closeRadialMenu()
                    squeezeClosedMenu = true
                } else {
                    openRadialMenu()
                    squeezeClosedMenu = false
                }
            } else if action.isHold {
                activeHold = action
                perform(action, trigger: .began)
            }
        case .ended, .cancelled:
            if action == .radialMenu {
                // Отпустил сжатие над пунктом — выполнить его. Иначе меню остаётся до касания.
                if !squeezeClosedMenu, squeeze.phase == .ended, let menu = radialMenu, let index = menu.highlighted {
                    performItem(menu.items[index], at: lastPoint ?? menu.center)
                    closeRadialMenu()
                }
                squeezeClosedMenu = false
            } else if let held = activeHold {
                activeHold = nil
                perform(held, trigger: .ended)
            } else if squeeze.phase == .ended {
                perform(action, trigger: .tap)
            }
        default:
            break
        }
    }

    private enum Trigger {
        case tap, began, ended
    }

    private func perform(_ action: PencilAction, trigger: Trigger) {
        switch action {
        case .none:
            return
        case .radialMenu:
            guard trigger == .tap else { return }
            if radialMenu != nil { closeRadialMenu() } else { openRadialMenu() }
            return
        case .toggleEraser:
            guard trigger == .tap else { return }
            penState.eraser.toggle()
            penState.flash(penState.eraser ? tr("Ластик", "Eraser") : tr("Кисть", "Brush"))
            resendHoverState()
        case .undo:
            guard trigger == .tap else { return }
            link.sendAction(.tap, profiles.active.undo.combo)
            penState.flash(tr("Отмена", "Undo"))
        case .redo:
            guard trigger == .tap else { return }
            link.sendAction(.tap, profiles.active.redo.combo)
            penState.flash(tr("Повтор", "Redo"))
        case .holdBarrel:
            switch trigger {
            case .began: barrelHeld = true
            case .ended: barrelHeld = false
            case .tap: return
            }
            resendHoverState()
        case .holdSpace:
            hold(KeyCombo(mods: [], vk: VK.space), trigger)
        case .holdAlt:
            hold(KeyCombo(mods: [], vk: VK.alt), trigger)
        }
        if settings.haptics && trigger != .ended {
            canvasFeedback.alignmentOccurred(at: lastPoint ?? CGPoint(x: bounds.midX, y: bounds.midY))
        }
    }

    private func hold(_ combo: KeyCombo, _ trigger: Trigger) {
        switch trigger {
        case .began: link.sendAction(.down, combo)
        case .ended: link.sendAction(.up, combo)
        case .tap: link.sendAction(.tap, combo)
        }
    }

    // MARK: - Радиальное меню

    private func openRadialMenu() {
        closeRadialMenu()
        guard connected else { return }
        let items = profiles.active.radial
        guard !items.isEmpty else { return }
        var c = lastPoint ?? CGPoint(x: bounds.midX, y: bounds.midY)
        let r = RadialMenuView.outer + 12
        c.x = min(max(c.x, r), max(bounds.width - r, r))
        c.y = min(max(c.y, r), max(bounds.height - r, r))
        let menu = RadialMenuView(items: items, center: c)
        addSubview(menu)
        radialMenu = menu
        if let p = lastPoint { menu.highlight(atParentPoint: p) }
        if settings.haptics { canvasFeedback.alignmentOccurred(at: c) }
    }

    private func closeRadialMenu() {
        radialMenu?.dismiss()
        radialMenu = nil
    }

    private func performItem(_ item: KeyAction, at point: CGPoint) {
        link.sendAction(.tap, item.combo)
        penState.flash(item.label)
        if settings.haptics { canvasFeedback.alignmentOccurred(at: point) }
    }

    // MARK: - Тапы пальцами

    @objc private func onTwoFingerTap() {
        guard fingerMode == .gestures, connected else { return }
        link.sendAction(.tap, profiles.active.undo.combo)
        penState.flash(tr("Отмена", "Undo"))
    }

    @objc private func onThreeFingerTap() {
        guard fingerMode == .gestures, connected else { return }
        link.sendAction(.tap, profiles.active.redo.combo)
        penState.flash(tr("Повтор", "Redo"))
    }

    @objc private func onFourFingerTap() {
        penState.barVisible.toggle()
    }

    // MARK: - «Мгновенный штрих»

    /// Пока видео с ПК догоняет, под Pencil рисуется тонкая временная линия.
    private var inkEnabled: Bool { settings.wetInk && mode.hasVideo && connected }

    /// Сколько живёт временная линия: примерно столько, сколько идёт кадр с ПК.
    private var inkLifetime: CFTimeInterval {
        let rtt = (link.rttMs ?? 30) / 1000
        let frame = 1.0 / Double(max(settings.videoFps, 30))
        return min(max(rtt * 1.5 + frame * 2 + 0.06, 0.08), 0.35)
    }

    private func inkBegin(_ p: CGPoint) {
        guard inkEnabled else { return }
        if !inkActive.isEmpty { inkFading.append(inkActive) }
        inkActive = [InkPoint(point: p, time: CACurrentMediaTime())]
        startInkLink()
    }

    private func inkAdd(_ p: CGPoint) {
        guard inkEnabled, !inkActive.isEmpty else { return }
        inkActive.append(InkPoint(point: p, time: CACurrentMediaTime()))
    }

    private func inkEnd() {
        guard !inkActive.isEmpty else { return }
        inkFading.append(inkActive)
        inkActive = []
    }

    private func clearInk() {
        inkActive = []
        inkFading = []
        inkLayer.path = nil
        inkLink?.invalidate()
        inkLink = nil
    }

    private func startInkLink() {
        guard inkLink == nil else { return }
        let displayLink = CADisplayLink(target: self, selector: #selector(inkTick))
        displayLink.preferredFrameRateRange = CAFrameRateRange(minimum: 60, maximum: 120, preferred: 120)
        displayLink.add(to: .main, forMode: .common)
        inkLink = displayLink
    }

    @objc private func inkTick() {
        let now = CACurrentMediaTime()
        let life = inkLifetime
        inkActive.removeAll { now - $0.time > life }
        for i in inkFading.indices {
            inkFading[i].removeAll { now - $0.time > life }
        }
        inkFading.removeAll { $0.count < 2 }

        let path = UIBezierPath()
        for stroke in inkFading + [inkActive] where stroke.count >= 2 {
            path.move(to: stroke[0].point)
            for p in stroke.dropFirst() { path.addLine(to: p.point) }
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        inkLayer.path = path.cgPath
        CATransaction.commit()

        if inkFading.isEmpty && inkActive.isEmpty && !isPenDown {
            inkLayer.path = nil
            inkLink?.invalidate()
            inkLink = nil
        }
    }

    // MARK: - Вспомогательное

    private var buttons: PenButtons {
        var b: PenButtons = []
        if penState.eraser { b.insert(.eraser) }
        if barrelHeld { b.insert(.barrel) }
        return b
    }

    private func normalized(_ p: CGPoint) -> (Float, Float) {
        guard activeRect.width > 1, activeRect.height > 1 else { return (0.5, 0.5) }
        let x = min(max((p.x - activeRect.minX) / activeRect.width, 0), 1)
        let y = min(max((p.y - activeRect.minY) / activeRect.height, 0), 1)
        return (Float(x), Float(y))
    }

    private func send(_ s: PenSample) {
        link.sendPen(s)
    }

    private func showDot(at p: CGPoint, down: Bool) {
        lastPoint = p
        updateCursorLayer()
        guard settings.showPenDot, mode == .tablet else {
            dotLayer.isHidden = true
            return
        }
        let size: CGFloat = down ? 10 : 14
        let color: UIColor
        if penState.eraser {
            color = .systemPink
        } else if down {
            color = .systemTeal
        } else {
            color = UIColor(white: 1, alpha: 0.55)
        }
        CATransaction.begin()
        CATransaction.setDisableActions(true)
        dotLayer.isHidden = false
        dotLayer.bounds = CGRect(x: 0, y: 0, width: size, height: size)
        dotLayer.cornerRadius = size / 2
        dotLayer.backgroundColor = color.cgColor
        dotLayer.position = p
        CATransaction.commit()
    }
}

/// Обёртка для SwiftUI.
struct PenSurface: UIViewRepresentable {
    var target: PCLink.TargetDisplay?
    var keepAspect: Bool
    var connected: Bool
    var mode: WorkMode
    var panelSide: PanelSide
    var fingerMode: FingerMode

    func makeUIView(context: Context) -> PenSurfaceView {
        PenSurfaceView(frame: .zero)
    }

    func updateUIView(_ view: PenSurfaceView, context: Context) {
        view.configure(target: target, keepAspect: keepAspect, connected: connected, mode: mode,
                       panelSide: panelSide, fingerMode: fingerMode)
    }
}
