#pragma once
// Шифрование связи по Wi-Fi (по кабелю оно не нужно — кабель и так «свой»).
//
// Схема: iPad передаёт ПК случайный общий секрет (32 байта) — по кабелю или после
// привязки по коду (ECDH + одинаковый 6-значный код на обоих экранах).
// По Wi-Fi стороны доказывают друг другу знание секрета (HMAC-SHA256 со случайными числами),
// затем каждое сообщение шифруется AES-256-GCM: отдельный ключ на каждое направление,
// счётчик сообщений в nonce (повтор или подмена сообщения не пройдёт).
// Секрет на ПК хранится зашифрованным средствами Windows (DPAPI) — только для этой учётной записи.

#include <windows.h>
#include <bcrypt.h>

#include <cstdint>
#include <string>
#include <vector>

namespace crypto {

using Bytes = std::vector<uint8_t>;

bool random(uint8_t* out, size_t n);
Bytes sha256(const Bytes& data);
Bytes hmacSha256(const Bytes& key, const Bytes& data);
bool equalConstTime(const Bytes& a, const Bytes& b);

// Обмен ключами ECDH P-256 — для привязки iPad по коду, без кабеля.
class EcdhP256 {
public:
    EcdhP256() = default;
    EcdhP256(const EcdhP256&) = delete;
    EcdhP256& operator=(const EcdhP256&) = delete;
    ~EcdhP256() { reset(); }

    bool generate();
    void reset();
    // Открытый ключ: 65 байт, 0x04 ‖ X ‖ Y (как x963Representation в CryptoKit).
    const Bytes& publicKey() const { return pub_; }
    // Общий секрет — координата X общей точки, 32 байта big-endian (как в CryptoKit).
    bool agree(const Bytes& peerPublic, Bytes& secret) const;

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
    Bytes pub_;
};

// AES-256-GCM. nonce = 4 нулевых байта + 8 байт счётчика (big-endian), AAD — тип сообщения.
class AesGcm {
public:
    AesGcm() = default;
    AesGcm(const AesGcm&) = delete;
    AesGcm& operator=(const AesGcm&) = delete;
    ~AesGcm() { reset(); }

    bool init(const Bytes& key32);
    void reset();
    bool ready() const { return key_ != nullptr; }

    // Результат: шифротекст + 16 байт метки.
    bool seal(uint64_t counter, uint8_t aad, const uint8_t* plain, size_t n, Bytes& out);
    bool open(uint64_t counter, uint8_t aad, const uint8_t* data, size_t n, Bytes& out);

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_KEY_HANDLE key_ = nullptr;
};

// DPAPI: зашифровать/расшифровать для текущего пользователя Windows.
bool protect(const Bytes& plain, Bytes& out);
bool unprotect(const Bytes& data, Bytes& out);

// Привязка iPad для Wi-Fi (HKCU\Software\ComboPad\Pairing).
struct Pairing {
    std::string deviceId;
    Bytes secret;          // 32 байта
    std::string lastIp;    // последний известный адрес iPad в сети Wi-Fi
    bool valid() const { return !deviceId.empty() && secret.size() == 32; }
};

bool loadPairing(Pairing& p);
bool savePairing(const Pairing& p);
void forgetPairing();

}  // namespace crypto
