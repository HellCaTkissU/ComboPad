import CryptoKit
import Foundation
import Security

/// Секрет для Wi-Fi и постоянный идентификатор этого iPad.
/// Секрет создаётся один раз и хранится в Keychain. ПК получает его по кабелю
/// или зашифрованным после привязки по коду — никогда открытым текстом по сети.
enum WiFiIdentity {
    static let deviceId: String = {
        if let s = UserDefaults.standard.string(forKey: "deviceId"), !s.isEmpty { return s }
        let s = UUID().uuidString
        UserDefaults.standard.set(s, forKey: "deviceId")
        return s
    }()

    static let secret: Data = {
        if let d = loadFromKeychain() { return d }
        var bytes = [UInt8](repeating: 0, count: 32)
        _ = SecRandomCopyBytes(kSecRandomDefault, bytes.count, &bytes)
        let d = Data(bytes)
        saveToKeychain(d)
        return d
    }()

    private static let service = "ComboPad.wifi"
    private static let account = "secret"

    private static func loadFromKeychain() -> Data? {
        let query: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account,
            kSecReturnData as String: true,
            kSecMatchLimit as String: kSecMatchLimitOne,
        ]
        var result: CFTypeRef?
        guard SecItemCopyMatching(query as CFDictionary, &result) == errSecSuccess,
              let data = result as? Data, data.count == 32 else { return nil }
        return data
    }

    private static func saveToKeychain(_ data: Data) {
        let match: [String: Any] = [
            kSecClass as String: kSecClassGenericPassword,
            kSecAttrService as String: service,
            kSecAttrAccount as String: account,
        ]
        SecItemDelete(match as CFDictionary)
        var add = match
        add[kSecValueData as String] = data
        add[kSecAttrAccessible as String] = kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly
        SecItemAdd(add as CFDictionary, nil)
    }

    static func randomBytes(_ count: Int) -> Data {
        var bytes = [UInt8](repeating: 0, count: count)
        _ = SecRandomCopyBytes(kSecRandomDefault, count, &bytes)
        return Data(bytes)
    }
}

/// Привязка ПК по коду, без кабеля (PROTOCOL.md, «Привязка по коду»):
/// обмен ключами ECDH P-256, обязательство iPad и 6-значный код, одинаковый на обоих экранах.
final class CodePairing {
    let pcName: String
    let pcPublicKey: Data
    let nonce = WiFiIdentity.randomBytes(16)  // Ni — раскрывается только после числа ПК
    private let privateKey = P256.KeyAgreement.PrivateKey()
    private(set) var code: String?
    private var pairKey: SymmetricKey?

    /// nil — ключ ПК негодный.
    init?(pcPublicKey: Data, pcName: String) {
        guard pcPublicKey.count == 65,
              (try? P256.KeyAgreement.PublicKey(x963Representation: pcPublicKey)) != nil else { return nil }
        self.pcPublicKey = pcPublicKey
        self.pcName = pcName
    }

    /// Открытый ключ iPad: 65 байт, 0x04 ‖ X ‖ Y.
    var publicKey: Data { privateKey.publicKey.x963Representation }

    /// Обязательство C = HMAC(Ni, "combopad-commit" ‖ PKi ‖ PKp).
    var commitment: Data {
        SecureChannel.hmac(nonce, [Data("combopad-commit".utf8), publicKey, pcPublicKey])
    }

    /// После числа ПК: вычислить код и ключ привязки. false — что-то не так с ключом ПК.
    func finish(pcNonce: Data) -> Bool {
        guard pcNonce.count == 16,
              let pcKey = try? P256.KeyAgreement.PublicKey(x963Representation: pcPublicKey),
              let shared = try? privateKey.sharedSecretFromKeyAgreement(with: pcKey) else { return false }
        let z: Data = shared.withUnsafeBytes { Data($0) }
        var transcript = Data()
        transcript.append(publicKey)
        transcript.append(pcPublicKey)
        transcript.append(nonce)
        transcript.append(pcNonce)

        var codeInput = Data("combopad-code".utf8)
        codeInput.append(transcript)
        let digest = [UInt8](SHA256.hash(data: codeInput))
        var value: UInt32 = 0
        for i in 0..<4 {
            value = (value << 8) | UInt32(digest[i])
        }
        code = CodePairing.format(value % 1_000_000)
        pairKey = SymmetricKey(data: SecureChannel.hmac(z, [Data("combopad-pair-key".utf8), transcript]))
        return true
    }

    /// 123456 -> «123 456».
    static func format(_ n: UInt32) -> String {
        let high = String(n / 1000)
        let low = String(n % 1000)
        return String(repeating: "0", count: max(0, 3 - high.count)) + high + " " +
            String(repeating: "0", count: max(0, 3 - low.count)) + low
    }

    /// Секрет для Wi-Fi и id, зашифрованные ключом привязки (nonce — нули, доп. данные — тип сообщения).
    func sealSecret(_ secret: Data, deviceId: String) -> [UInt8]? {
        guard let key = pairKey else { return nil }
        var w = ByteWriter()
        for b in secret { w.u8(b) }
        w.str(deviceId)
        guard let n = try? AES.GCM.Nonce(data: Data(count: 12)),
              let box = try? AES.GCM.seal(Data(w.bytes), using: key, nonce: n,
                                          authenticating: Data([MsgType.pairSecret.rawValue])) else { return nil }
        return [UInt8](box.ciphertext) + [UInt8](box.tag)
    }
}

/// Шифрованный канал по Wi-Fi: AES-256-GCM, отдельный ключ на каждое направление,
/// nonce = 4 нулевых байта + номер сообщения (big-endian), доп. данные — тип сообщения.
final class SecureChannel {
    private let sendKey: SymmetricKey
    private let recvKey: SymmetricKey
    private var sendCounter: UInt64 = 0
    private var recvCounter: UInt64 = 0

    init(sendKey: Data, recvKey: Data) {
        self.sendKey = SymmetricKey(data: sendKey)
        self.recvKey = SymmetricKey(data: recvKey)
    }

    private static func nonce(_ counter: UInt64) throws -> AES.GCM.Nonce {
        var bytes = [UInt8](repeating: 0, count: 12)
        for i in 0..<8 {
            bytes[4 + i] = UInt8(truncatingIfNeeded: counter >> UInt64(8 * (7 - i)))
        }
        return try AES.GCM.Nonce(data: bytes)
    }

    /// Шифротекст + 16 байт метки.
    func seal(type: UInt8, payload: [UInt8]) throws -> [UInt8] {
        let n = try SecureChannel.nonce(sendCounter)
        let box = try AES.GCM.seal(Data(payload), using: sendKey, nonce: n, authenticating: Data([type]))
        sendCounter += 1
        return [UInt8](box.ciphertext) + [UInt8](box.tag)
    }

    func open(type: UInt8, data: [UInt8]) throws -> [UInt8] {
        guard data.count >= 16 else { throw CryptoKitError.incorrectParameterSize }
        let n = try SecureChannel.nonce(recvCounter)
        let split = data.count - 16
        let box = try AES.GCM.SealedBox(nonce: n, ciphertext: Data(data[0..<split]), tag: Data(data[split...]))
        let plain = try AES.GCM.open(box, using: recvKey, authenticating: Data([type]))
        recvCounter += 1
        return [UInt8](plain)
    }

    static func hmac(_ key: Data, _ parts: [Data]) -> Data {
        var h = HMAC<SHA256>(key: SymmetricKey(data: key))
        for p in parts { h.update(data: p) }
        return Data(h.finalize())
    }

    /// Сравнение без утечки по времени.
    static func equal(_ a: Data, _ b: Data) -> Bool {
        guard a.count == b.count, !a.isEmpty else { return false }
        var diff: UInt8 = 0
        for (x, y) in zip(a, b) { diff |= x ^ y }
        return diff == 0
    }
}
