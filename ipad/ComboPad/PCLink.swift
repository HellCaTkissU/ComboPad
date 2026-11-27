import CoreGraphics
import Foundation
import Network

/// Получатель курсора ПК (вызывается на главном потоке).
protocol CursorSink: AnyObject {
    func cursorShapeChanged(_ image: CGImage?, width: Int, height: Int, hotX: Int, hotY: Int)
    func cursorMoved(x: Float, y: Float, visible: Bool)
}

/// Связь с ПК. iPad — сервер: слушает порт 47800, а ПК подключается сам
/// (по кабелю — через службу Apple Mobile Device на ПК, по Wi-Fi — напрямую).
final class PCLink: ObservableObject {
    static let shared = PCLink()

    enum Status: Equatable {
        case starting
        case waiting
        case connecting
        case connected(peer: String)
        case failed(String)
    }

    /// Область на ПК, которой управляет перо (размер нужен, чтобы сохранить пропорции).
    struct TargetDisplay: Equatable {
        var width: Int
        var height: Int
        var name: String

        var aspect: CGFloat {
            height > 0 ? CGFloat(width) / CGFloat(height) : 16.0 / 9.0
        }
    }

    /// Что сообщил ПК о видеопотоке.
    struct VideoInfo: Equatable {
        var width: Int
        var height: Int
        var sourceWidth: Int
        var sourceHeight: Int
        var capture: String
        var encoder: String
    }

    /// Привязка ПК по коду (Wi-Fi без кабеля) — что показывать на экране.
    enum PairingStage: Equatable {
        case off
        case searching                            // ждём, пока ПК найдёт iPad в сети
        case confirm(code: String, pc: String)    // показать код: совпадает с кодом на ПК?
        case waitingPC(code: String, pc: String)  // на iPad подтвердили, ждём «Да» на ПК
        case done(pc: String)
        case failed(String)
    }

    @Published private(set) var pairing: PairingStage = .off
    @Published private(set) var status: Status = .starting
    @Published private(set) var rttMs: Double?
    @Published private(set) var target: TargetDisplay?
    @Published private(set) var videoInfo: VideoInfo?
    @Published private(set) var videoError: String?
    @Published private(set) var videoNotice: String?  // «подключаю второй монитор…» и т. п.
    @Published private(set) var videoFps: Int = 0

    /// Кто рисует курсор ПК. Задаётся и читается только на главном потоке.
    weak var cursorSink: CursorSink?

    var isConnected: Bool {
        if case .connected = status { return true }
        return false
    }

    var errorMessage: String? {
        if case .failed(let message) = status { return message }
        return nil
    }

    // Всё, что ниже, меняется только на этой очереди.
    private let queue = DispatchQueue(label: "combopad.link", qos: .userInteractive)
    private var listener: NWListener?
    private var connection: NWConnection?
    private var parser = FrameParser()
    private var pingTimer: DispatchSourceTimer?
    private var seq: UInt32 = 0
    private var allowWiFi = false
    private var started = false
    private var deviceName = "iPad"
    private var helloDone = false

    // Wi-Fi: проверка «свой — чужой» и шифрование. По кабелю (соединение «изнутри» iPad) не нужны.
    private var isLocalLink = true
    private var channel: SecureChannel?
    private var authNonce: Data?
    private var authTimeout: DispatchWorkItem?
    private var lastRx: UInt64 = 0  // когда от ПК последний раз что-то пришло

    // Привязка по коду: режим ожидания (3 минуты) и текущий обмен с ПК.
    private var pairingMode = false
    private var pairingModeTimer: DispatchWorkItem?
    private var codePairing: CodePairing?
    private var codeConfirmed = false

    /// Что iPad хочет от видео сейчас и что уже отправлено ПК.
    private struct VideoRequest: Equatable {
        var enabled = false
        var viewWidth = 0
        var viewHeight = 0
        var quality: VideoQuality = .balanced
        var fps = 60
    }
    private var videoRequest = VideoRequest()
    private var sentVideoRequest: VideoRequest?
    private var lastKeyframeRequest: UInt64 = 0

    /// Виртуальный второй монитор: нужен ли и какой.
    private struct DisplayRequest: Equatable {
        var enabled = false
        var width = 0   // экран iPad в пикселях, текущая ориентация
        var height = 0
        var hz = 60
        var scale = 200
        var position = 0
    }
    private var displayRequest = DisplayRequest()
    private var sentDisplayRequest: DisplayRequest?

    private init() {}

    // MARK: - Видео и второй монитор

    /// Размер области на экране iPad в пикселях (меняется при повороте и смене монитора).
    func setVideoViewport(width: Int, height: Int) {
        queue.async {
            self.videoRequest.viewWidth = width
            self.videoRequest.viewHeight = height
            self.sendVideoRequestIfNeeded()
        }
    }

    /// Размер всего экрана iPad в пикселях (для второго монитора).
    func setScreenSize(width: Int, height: Int) {
        queue.async {
            self.displayRequest.width = width
            self.displayRequest.height = height
            self.sendDisplayRequestIfNeeded()
        }
    }

    /// Режим работы и настройки видео/монитора.
    func applySettings(mode: WorkMode, quality: VideoQuality, fps: Int, monitorScale: Int,
                       monitorPosition: MonitorPosition) {
        queue.async {
            self.videoRequest.enabled = mode.hasVideo
            self.videoRequest.quality = quality
            self.videoRequest.fps = fps
            self.displayRequest.enabled = mode == .monitor
            self.displayRequest.hz = fps >= 100 ? 120 : 60
            self.displayRequest.scale = monitorScale
            self.displayRequest.position = monitorPosition.rawValue
            if !mode.hasVideo { VideoPipe.shared.reset() }
            // Сначала монитор (чтобы ПК начал его создавать), затем видео.
            self.sendDisplayRequestIfNeeded()
            self.sendVideoRequestIfNeeded()
        }
    }

    private func sendDisplayRequestIfNeeded(force: Bool = false) {
        guard connection != nil, helloDone else { return }
        guard displayRequest.width > 0, displayRequest.height > 0 else { return }
        if !force && sentDisplayRequest == displayRequest { return }
        sentDisplayRequest = displayRequest
        let d = displayRequest
        sendFrame(Msg.displayRequest(enabled: d.enabled, width: d.width, height: d.height, hz: d.hz,
                                     scalePercent: d.scale, position: d.position))
    }

    private func sendVideoRequestIfNeeded(force: Bool = false) {
        guard connection != nil, helloDone else { return }
        // Пока область неизвестна (нет размера монитора ПК), видео не просим.
        guard videoRequest.viewWidth > 0, videoRequest.viewHeight > 0 else { return }
        if !force && sentVideoRequest == videoRequest { return }
        sentVideoRequest = videoRequest
        let r = videoRequest
        let w = Int(Double(r.viewWidth) * r.quality.scale)
        let h = Int(Double(r.viewHeight) * r.quality.scale)
        sendFrame(Msg.videoControl(enabled: r.enabled, maxWidth: w, maxHeight: h, fps: r.fps,
                                   bitrateKbps: r.quality.bitrateKbps))
        if !r.enabled {
            DispatchQueue.main.async {
                self.videoInfo = nil
                self.videoError = nil
                self.videoNotice = nil
                self.videoFps = 0
            }
        }
    }

    private func requestKeyframe() {
        let now = MonoClock.micros()
        guard now &- lastKeyframeRequest > 300_000 else { return }  // не чаще ~3 раз в секунду
        lastKeyframeRequest = now
        sendFrame(Msg.keyframeRequest())
    }

    // MARK: - Отправка (единая точка: по Wi-Fi всё шифруется)

    /// allowPlain — только для сообщений знакомства по Wi-Fi (до включения шифрования).
    private func sendFrame(_ data: Data, allowPlain: Bool = false) {
        guard let c = connection else { return }
        if let ch = channel {
            let bytes = [UInt8](data)
            guard bytes.count >= Proto.headerSize else { return }
            guard let enc = try? ch.seal(type: bytes[0], payload: Array(bytes[Proto.headerSize...])) else {
                c.cancel()
                return
            }
            var w = ByteWriter()
            w.u8(bytes[0])
            w.u8(bytes[1] | 1)
            w.u32(UInt32(enc.count))
            c.send(content: Data(w.bytes + enc), completion: .idempotent)
        } else if isLocalLink || allowPlain {
            c.send(content: data, completion: .idempotent)
        }
        // По Wi-Fi до проверки «свой — чужой» ничего не отправляем.
    }

    /// Соединение пришло «изнутри» iPad — это кабель (служба Apple на ПК пробрасывает его через USB).
    private static func isLocal(_ endpoint: NWEndpoint) -> Bool {
        guard case let .hostPort(host, _) = endpoint else { return false }
        switch host {
        case .ipv4(let a):
            return a.isLoopback
        case .ipv6(let a):
            return a.isLoopback || (a.asIPv4?.isLoopback ?? false)
        case .name(let n, _):
            return n == "localhost"
        @unknown default:
            return false
        }
    }

    private func startAuth() {
        let nonce = WiFiIdentity.randomBytes(16)
        authNonce = nonce
        sendFrame(Msg.authHello(nonce: nonce, deviceId: WiFiIdentity.deviceId, wantsPairing: pairingMode,
                                name: deviceName), allowPlain: true)
        armAuthTimeout(seconds: 5)
    }

    /// Если ПК не сделает следующий шаг знакомства вовремя — соединение закрывается.
    private func armAuthTimeout(seconds: Double) {
        authTimeout?.cancel()
        let conn = connection
        let timeout = DispatchWorkItem { [weak self] in
            guard let self = self, self.channel == nil, let c = conn, self.connection === c else { return }
            c.cancel()
        }
        authTimeout = timeout
        queue.asyncAfter(deadline: .now() + seconds, execute: timeout)
    }

    /// Сообщения по Wi-Fi до включения шифрования: знакомство и привязка по коду.
    private func handlePreAuth(_ frame: Frame) {
        switch MsgType(rawValue: frame.type) {
        case .authProof?:
            handleAuthProof(frame.payload)
        case .pairRequest?:
            handlePairRequest(frame.payload)
        case .pairNonce?:
            handlePairNonce(frame.payload)
        case .pairCancel?:
            var r = ByteReader(frame.payload)
            let reason = (try? r.str()) ?? ""
            let wasPairing = codePairing != nil
            codePairing = nil
            connection?.cancel()
            if wasPairing {
                stopPairingMode(message: reason.isEmpty ? tr("Подключение отменено на ПК.", "Pairing was cancelled on the PC.")
                                                         : tr("Подключение отменено на ПК (\(reason)).", "Pairing was cancelled on the PC (\(L10n.fromPC(reason)))."))
            }
        default:
            connection?.cancel()
        }
    }

    private func handlePairRequest(_ payload: [UInt8]) {
        guard pairingMode, codePairing == nil, payload.count >= 65 else {
            connection?.cancel()  // привязку не просили — чужой ПК
            return
        }
        var r = ByteReader(Array(payload[65...]))
        let name = (try? r.str()) ?? ""
        guard let p = CodePairing(pcPublicKey: Data(payload[0..<65]), pcName: name.isEmpty ? tr("ПК", "PC") : name) else {
            connection?.cancel()
            return
        }
        codePairing = p
        codeConfirmed = false
        sendFrame(Msg.pairCommit(publicKey: p.publicKey, commitment: p.commitment), allowPlain: true)
        armAuthTimeout(seconds: 10)
    }

    private func handlePairNonce(_ payload: [UInt8]) {
        guard let p = codePairing, p.code == nil, payload.count >= 16,
              p.finish(pcNonce: Data(payload[0..<16])), let code = p.code else {
            connection?.cancel()
            return
        }
        sendFrame(Msg.pairReveal(nonce: p.nonce), allowPlain: true)
        armAuthTimeout(seconds: 120)  // время, чтобы сравнить коды и нажать кнопки
        publishPairing(.confirm(code: code, pc: p.pcName))
    }

    private func handleAuthProof(_ payload: [UInt8]) {
        // Во время привязки по коду ПК может доказывать знание секрета только после «Совпадает» на iPad.
        guard payload.count >= 48, let nonceI = authNonce, codePairing == nil || codeConfirmed else {
            connection?.cancel()
            return
        }
        let nonceP = Data(payload[0..<16])
        let mac = Data(payload[16..<48])
        let secret = WiFiIdentity.secret
        let expected = SecureChannel.hmac(secret, [Data("combopad-pc".utf8), nonceI, nonceP])
        guard SecureChannel.equal(mac, expected) else {
            // ПК не знает секрет — это не «наш» компьютер.
            connection?.cancel()
            return
        }
        let okMac = SecureChannel.hmac(secret, [Data("combopad-ipad".utf8), nonceP, nonceI])
        sendFrame(Msg.authOk(mac: okMac), allowPlain: true)
        let keyPC = SecureChannel.hmac(secret, [Data("combopad-key-pc".utf8), nonceI, nonceP])
        let keyIPad = SecureChannel.hmac(secret, [Data("combopad-key-ipad".utf8), nonceI, nonceP])
        channel = SecureChannel(sendKey: keyIPad, recvKey: keyPC)
        authTimeout?.cancel()
        authTimeout = nil
        if let p = codePairing {
            // Привязка по коду завершена: ПК получил секрет и доказал это.
            codePairing = nil
            codeConfirmed = false
            stopPairingMode(message: nil)
            publishPairing(.done(pc: p.pcName))
        }
        sendFrame(Msg.hello(name: deviceName))
        startPing()
    }

    // MARK: - Привязка по коду (Wi-Fi без кабеля)

    /// «Подключить ПК по Wi-Fi»: 3 минуты iPad объявляет в сети, что ждёт привязки.
    func startPairing() {
        queue.async {
            self.pairingMode = true
            self.pairingModeTimer?.cancel()
            let timer = DispatchWorkItem { [weak self] in
                guard let self = self, self.pairingMode else { return }
                if self.codePairing != nil {
                    // Обмен с ПК уже идёт — пусть закончится, но новых ПК больше не ждём.
                    self.pairingMode = false
                    self.updateAdvertisement()
                    return
                }
                self.stopPairingMode(message: tr("ПК не нашёл iPad за 3 минуты. Проверь, что ComboPad запущен на ПК, "
                                     + "а ПК и iPad подключены к одной сети Wi-Fi.",
                                     "The PC didn't find the iPad in 3 minutes. Make sure ComboPad is running "
                                     + "on the PC and the PC and the iPad are on the same Wi-Fi network."))
            }
            self.pairingModeTimer = timer
            self.queue.asyncAfter(deadline: .now() + 180, execute: timer)
            if !self.allowWiFi {
                self.allowWiFi = true
                if self.started { self.startListener() }
            } else {
                self.updateAdvertisement()
            }
            self.publishPairing(.searching)
        }
    }

    func cancelPairing() {
        queue.async {
            if self.codePairing != nil {
                self.sendFrame(Msg.pairCancel(reason: "отменено на iPad"), allowPlain: true)
                self.codePairing = nil
                self.connection?.cancel()
            }
            self.stopPairingMode(message: nil)
        }
    }

    /// Ответ на вопрос «Код совпадает с кодом на ПК?».
    func answerPairingCode(matches: Bool) {
        queue.async {
            guard let p = self.codePairing, !self.codeConfirmed, let code = p.code else { return }
            guard matches, let sealed = p.sealSecret(WiFiIdentity.secret, deviceId: WiFiIdentity.deviceId) else {
                // Коды разные — на связи не тот ПК (или кто-то посередине). Ждём дальше.
                self.sendFrame(Msg.pairCancel(reason: "коды не совпали"), allowPlain: true)
                self.codePairing = nil
                self.connection?.cancel()
                if self.pairingMode { self.publishPairing(.searching) }
                return
            }
            self.codeConfirmed = true
            self.sendFrame(Msg.pairSecret(sealed), allowPlain: true)
            self.publishPairing(.waitingPC(code: code, pc: p.pcName))
        }
    }

    /// Убрать сообщение об итоге привязки.
    func dismissPairingMessage() {
        DispatchQueue.main.async {
            switch self.pairing {
            case .done, .failed: self.pairing = .off
            default: break
            }
        }
    }

    /// message == nil — тихо выйти из режима привязки, иначе показать сообщение.
    private func stopPairingMode(message: String?) {
        let wasOn = pairingMode
        pairingMode = false
        pairingModeTimer?.cancel()
        pairingModeTimer = nil
        if wasOn { updateAdvertisement() }
        if let m = message {
            publishPairing(.failed(m))
        } else {
            publishPairing(.off)
        }
    }

    private func publishPairing(_ stage: PairingStage) {
        DispatchQueue.main.async {
            if self.pairing != stage { self.pairing = stage }
            if case .done = stage {
                // Сообщение об успехе само исчезнет через несколько секунд.
                DispatchQueue.main.asyncAfter(deadline: .now() + 4) {
                    if case .done = self.pairing { self.pairing = .off }
                }
            }
        }
    }

    /// Bonjour: имя iPad и запись TXT (id iPad и ждёт ли он привязки) — по ним ПК находит «свой» iPad.
    private func makeService() -> NWListener.Service {
        var txt = Data()
        for item in ["id=\(WiFiIdentity.deviceId)", "pair=\(pairingMode ? 1 : 0)", "v=\(Proto.version)"] {
            let bytes = Array(item.utf8.prefix(255))
            txt.append(UInt8(bytes.count))
            txt.append(contentsOf: bytes)
        }
        return NWListener.Service(name: deviceName, type: "_combopad._tcp", domain: nil, txtRecord: txt)
    }

    private func updateAdvertisement() {
        guard allowWiFi, let l = listener else { return }
        l.service = makeService()
    }

    // MARK: - Управление

    func start(allowWiFi: Bool, deviceName: String) {
        queue.async {
            guard !self.started else { return }
            self.started = true
            self.allowWiFi = allowWiFi
            self.deviceName = deviceName
            self.startListener()
        }
    }

    func setAllowWiFi(_ value: Bool) {
        queue.async {
            guard self.allowWiFi != value else { return }
            self.allowWiFi = value
            if self.started { self.startListener() }
        }
    }

    /// Вызывается при возвращении приложения на передний план.
    func ensureListening() {
        queue.async {
            if self.started && self.listener == nil { self.startListener() }
        }
    }

    func sendPen(_ sample: PenSample) {
        queue.async {
            guard self.connection != nil else { return }
            self.seq &+= 1
            self.sendFrame(Msg.pen(seq: self.seq, timeMicros: MonoClock.micros(), sample))
        }
    }

    func sendAction(_ kind: ActionKind, _ combo: KeyCombo) {
        queue.async {
            self.sendFrame(Msg.action(kind, combo))
        }
    }

    func sendTouch(_ contacts: [TouchContact]) {
        queue.async {
            self.sendFrame(Msg.touch(contacts))
        }
    }

    // MARK: - Сервер

    private func startListener() {
        if let old = listener {
            old.stateUpdateHandler = nil
            old.newConnectionHandler = nil
            old.cancel()
            listener = nil
        }

        let params = NWParameters.tcp
        if let tcp = params.defaultProtocolStack.transportProtocol as? NWProtocolTCP.Options {
            tcp.noDelay = true
        }
        params.allowLocalEndpointReuse = true
        if !allowWiFi {
            // Только соединения «изнутри» iPad — так приходят соединения по кабелю. Wi-Fi закрыт.
            params.requiredInterfaceType = .loopback
        }

        let newListener: NWListener
        do {
            newListener = try NWListener(using: params, on: NWEndpoint.Port(rawValue: Proto.port)!)
        } catch {
            publish(.failed(tr("Не удалось открыть порт \(Proto.port): \(error.localizedDescription)", "Couldn't open port \(Proto.port): \(error.localizedDescription)")))
            retryListenerLater()
            return
        }

        if allowWiFi {
            // Объявляем себя в сети (Bonjour) — ComboPad на ПК найдёт iPad сам.
            newListener.service = makeService()
        }
        newListener.newConnectionHandler = { [weak self] conn in
            self?.accept(conn)
        }
        newListener.stateUpdateHandler = { [weak self, weak newListener] state in
            guard let self = self, let l = newListener, self.listener === l else { return }
            switch state {
            case .ready:
                if self.connection == nil { self.publish(.waiting) }
            case .failed(let error):
                // Уже есть соединение — оно живёт и без сервера; просто пробуем открыть порт снова.
                if self.connection == nil {
                    self.publish(.failed(tr("Порт \(Proto.port) недоступен: \(error.localizedDescription)", "Port \(Proto.port) is unavailable: \(error.localizedDescription)")))
                }
                l.cancel()
                self.listener = nil
                self.retryListenerLater()
            default:
                break
            }
        }
        listener = newListener
        newListener.start(queue: queue)
    }

    private func retryListenerLater() {
        queue.asyncAfter(deadline: .now() + 2) { [weak self] in
            guard let self = self, self.started, self.listener == nil else { return }
            self.startListener()
        }
    }

    private func accept(_ conn: NWConnection) {
        let local = PCLink.isLocal(conn.endpoint)
        // Одновременно — одно подключение. Новое (например, ПК переподключился) заменяет старое.
        if let old = connection {
            // По Wi-Fi нельзя вытеснить живое соединение или идущую привязку по коду:
            // иначе любой компьютер в сети мог бы обрывать связь. Кабель — можно всегда.
            let alive = helloDone && MonoClock.micros() &- lastRx < 3_000_000
            if !local && (alive || codePairing != nil) {
                conn.cancel()
                return
            }
            old.stateUpdateHandler = nil
            old.cancel()
            stopPing()
            if codePairing != nil {
                codePairing = nil
                codeConfirmed = false
                publishPairing(pairingMode ? .searching : .off)
            }
        }
        connection = conn
        parser = FrameParser()
        isLocalLink = local
        helloDone = false
        sentVideoRequest = nil
        sentDisplayRequest = nil
        lastRx = MonoClock.micros()
        channel = nil
        authNonce = nil
        authTimeout?.cancel()
        authTimeout = nil
        publish(.connecting)

        conn.stateUpdateHandler = { [weak self, weak conn] state in
            guard let self = self, let conn = conn, self.connection === conn else { return }
            switch state {
            case .ready:
                if self.isLocalLink {
                    self.sendFrame(Msg.hello(name: self.deviceName))
                    self.startPing()
                } else {
                    self.startAuth()  // Wi-Fi: сначала проверка «свой — чужой»
                }
                self.receive(on: conn)
            case .failed, .cancelled:
                self.dropConnection()
            default:
                break
            }
        }
        conn.start(queue: queue)
    }

    private func receive(on conn: NWConnection) {
        conn.receive(minimumIncompleteLength: 1, maximumLength: 1 << 20) { [weak self] data, _, isComplete, error in
            guard let self = self, self.connection === conn else { return }
            if let data = data, !data.isEmpty {
                self.lastRx = MonoClock.micros()
                self.parser.append(data)
                do {
                    while let frame = try self.parser.next() {
                        self.handle(frame)
                    }
                } catch {
                    conn.cancel()
                    return
                }
            }
            if isComplete || error != nil {
                conn.cancel()
                return
            }
            self.receive(on: conn)
        }
    }

    private func dropConnection() {
        connection?.stateUpdateHandler = nil
        connection?.cancel()
        connection = nil
        helloDone = false
        sentVideoRequest = nil
        sentDisplayRequest = nil
        channel = nil
        authNonce = nil
        authTimeout?.cancel()
        authTimeout = nil
        if codePairing != nil {
            // Связь оборвалась посреди привязки по коду.
            codePairing = nil
            codeConfirmed = false
            publishPairing(pairingMode ? .searching : .failed(tr("Связь с ПК прервалась. Попробуй ещё раз.", "The connection to the PC dropped. Try again.")))
        }
        stopPing()
        VideoPipe.shared.reset()
        DispatchQueue.main.async {
            self.rttMs = nil
            self.target = nil
            self.videoInfo = nil
            self.videoError = nil
            self.videoNotice = nil
            self.videoFps = 0
            self.cursorSink?.cursorMoved(x: 0, y: 0, visible: false)
        }
        publish(.waiting)
    }

    private func handle(_ incoming: Frame) {
        var frame = incoming
        if !isLocalLink {
            // Wi-Fi: до проверки принимается только доказательство ПК, после — только зашифрованное.
            guard let ch = channel else {
                handlePreAuth(frame)
                return
            }
            guard frame.flags & 1 != 0, let plain = try? ch.open(type: frame.type, data: frame.payload) else {
                connection?.cancel()
                return
            }
            frame = Frame(type: frame.type, flags: frame.flags, payload: plain)
        } else if frame.flags & 1 != 0 {
            connection?.cancel()
            return
        }

        guard let type = MsgType(rawValue: frame.type) else { return }  // сообщения будущих версий
        var r = ByteReader(frame.payload)
        switch type {
        case .hello:
            let version = (try? r.u16()) ?? 0
            let name = (try? r.str()) ?? ""
            helloDone = true
            publish(.connected(peer: name.isEmpty ? tr("ПК", "PC") : name))
            if isLocalLink {
                // По кабелю — передаём ПК секрет для Wi-Fi и свой адрес в сети.
                sendFrame(Msg.pairInfo(secret: WiFiIdentity.secret, deviceId: WiFiIdentity.deviceId,
                                       wifiAddress: NetInfo.wifiAddress() ?? ""))
                // Подключили кабель во время привязки по коду — кабель уже всё сделал.
                if pairingMode && codePairing == nil { stopPairingMode(message: nil) }
            }
            if version < Proto.version {
                DispatchQueue.main.async {
                    self.videoError = tr("Программа на ПК устарела — режимы «Зеркало» и «Монитор» появятся после её обновления", "The PC app is out of date — Mirror and Monitor modes will appear after you update it")
                }
            }
            sendDisplayRequestIfNeeded(force: true)
            sendVideoRequestIfNeeded(force: true)

        case .displayConfig:
            guard let w = try? r.u32(), let h = try? r.u32() else { return }
            let name = (try? r.str()) ?? ""
            let t = TargetDisplay(width: Int(w), height: Int(h), name: name)
            DispatchQueue.main.async { self.target = t }

        case .pong:
            guard let sent = try? r.u64() else { return }
            let now = MonoClock.micros()
            let rtt = now >= sent ? Double(now - sent) / 1000.0 : 0
            DispatchQueue.main.async { self.rttMs = rtt }

        case .videoFormat:
            guard let codec = try? r.u8(), codec == 1,
                  let w = try? r.u16(), let h = try? r.u16(),
                  let sw = try? r.u16(), let sh = try? r.u16() else { return }
            let capture = (try? r.str()) ?? ""
            let encoder = (try? r.str()) ?? ""
            VideoPipe.shared.reset()
            let info = VideoInfo(width: Int(w), height: Int(h), sourceWidth: Int(sw), sourceHeight: Int(sh),
                                 capture: capture, encoder: encoder)
            DispatchQueue.main.async { self.videoInfo = info }

        case .videoFrame:
            guard videoRequest.enabled else { return }
            if VideoPipe.shared.handleFrame(frame.payload) {
                requestKeyframe()
            }

        case .cursorShape:
            guard let w = try? r.u16(), let h = try? r.u16(),
                  let hx = try? r.u16(), let hy = try? r.u16() else { return }
            let pixels = Array(r.rest())
            let image = PCLink.makeCursorImage(width: Int(w), height: Int(h), bgra: pixels)
            DispatchQueue.main.async {
                self.cursorSink?.cursorShapeChanged(image, width: Int(w), height: Int(h), hotX: Int(hx), hotY: Int(hy))
            }

        case .cursorPos:
            guard let x = try? r.f32(), let y = try? r.f32(), let v = try? r.u8() else { return }
            DispatchQueue.main.async { self.cursorSink?.cursorMoved(x: x, y: y, visible: v != 0) }

        case .videoStatus:
            // 0 — всё в порядке, 1 — ошибка, 2 — идёт подготовка (например, создаётся второй монитор).
            let code = (try? r.u8()) ?? 0
            let message = (try? r.str()) ?? ""
            DispatchQueue.main.async {
                self.videoError = code == 1 ? message : nil
                self.videoNotice = code == 2 ? message : nil
            }

        case .appInfo:
            let exe = (try? r.str()) ?? ""
            DispatchQueue.main.async { ProfileStore.shared.setActiveExe(exe) }

        case .pen, .touch, .action, .ping, .videoControl, .keyframeRequest, .displayRequest,
             .pairInfo, .authHello, .authProof, .authOk,
             .pairRequest, .pairCommit, .pairNonce, .pairReveal, .pairSecret, .pairCancel:
            break  // не для iPad или только до шифрования
        }
    }

    /// Картинка курсора: BGRA с premultiplied alpha, как присылает ПК.
    private static func makeCursorImage(width: Int, height: Int, bgra: [UInt8]) -> CGImage? {
        guard width > 0, height > 0, bgra.count == width * height * 4 else { return nil }
        guard let provider = CGDataProvider(data: Data(bgra) as CFData) else { return nil }
        let info = CGBitmapInfo(rawValue: CGImageAlphaInfo.premultipliedFirst.rawValue)
            .union(.byteOrder32Little)
        return CGImage(width: width, height: height, bitsPerComponent: 8, bitsPerPixel: 32,
                       bytesPerRow: width * 4, space: CGColorSpace(name: CGColorSpace.sRGB)!,
                       bitmapInfo: info, provider: provider, decode: nil, shouldInterpolate: true,
                       intent: .defaultIntent)
    }

    // MARK: - Пинг (ПК по нему понимает, что iPad на связи)

    private func startPing() {
        stopPing()
        let timer = DispatchSource.makeTimerSource(queue: queue)
        timer.schedule(deadline: .now() + 0.2, repeating: 1.0)
        timer.setEventHandler { [weak self] in
            guard let self = self, self.connection != nil else { return }
            self.sendFrame(Msg.ping(MonoClock.micros()))
            let fps = VideoPipe.shared.takeFrameCount()
            DispatchQueue.main.async {
                if self.videoFps != fps { self.videoFps = fps }
            }
        }
        timer.resume()
        pingTimer = timer
    }

    private func stopPing() {
        pingTimer?.cancel()
        pingTimer = nil
    }

    private func publish(_ s: Status) {
        DispatchQueue.main.async {
            if self.status != s { self.status = s }
        }
    }
}

// MARK: - Показ для снимков экрана (DemoScreen): состояние без настоящего ПК.

extension PCLink {
    func applyDemo(_ screen: String) {
        switch screen {
        case "waiting", "onboarding":
            status = .waiting
        case "searching":
            status = .waiting
            pairing = .searching
        case "pairing":
            status = .waiting
            pairing = .confirm(code: "482 917", pc: "DESKTOP-ARTIST")
        default:  // connected, settings, monitor
            status = .connected(peer: "DESKTOP-ARTIST")
            rttMs = 3.4
            target = TargetDisplay(width: 2560, height: 1440, name: tr("Монитор 1", "Monitor 1"))
        }
    }
}
