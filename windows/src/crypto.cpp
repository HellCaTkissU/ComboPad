#include "crypto.h"

#include <dpapi.h>

#include <cstring>

namespace crypto {

namespace {

constexpr wchar_t kPairKey[] = L"Software\\ComboPad\\Pairing";

bool ok(NTSTATUS s) { return s >= 0; }

void makeNonce(uint64_t counter, uint8_t nonce[12]) {
    memset(nonce, 0, 12);
    for (int i = 0; i < 8; ++i) nonce[4 + i] = static_cast<uint8_t>(counter >> (8 * (7 - i)));
}

}  // namespace

bool random(uint8_t* out, size_t n) {
    return ok(BCryptGenRandom(nullptr, out, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

Bytes sha256(const Bytes& data) {
    Bytes out(32);
    const NTSTATUS s = BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, const_cast<PUCHAR>(data.data()),
                                  static_cast<ULONG>(data.size()), out.data(), 32);
    if (!ok(s)) out.clear();
    return out;
}

bool EcdhP256::generate() {
    reset();
    if (!ok(BCryptOpenAlgorithmProvider(&alg_, BCRYPT_ECDH_P256_ALGORITHM, nullptr, 0))) {
        alg_ = nullptr;
        return false;
    }
    if (!ok(BCryptGenerateKeyPair(alg_, &key_, 256, 0)) || !ok(BCryptFinalizeKeyPair(key_, 0))) {
        reset();
        return false;
    }
    // BCRYPT_ECCPUBLIC_BLOB: заголовок, затем X и Y по 32 байта (big-endian).
    Bytes blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
    ULONG size = 0;
    if (!ok(BCryptExportKey(key_, nullptr, BCRYPT_ECCPUBLIC_BLOB, blob.data(), static_cast<ULONG>(blob.size()),
                            &size, 0)) ||
        size != blob.size() || reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data())->cbKey != 32) {
        reset();
        return false;
    }
    pub_.assign(1, 0x04);
    pub_.insert(pub_.end(), blob.begin() + sizeof(BCRYPT_ECCKEY_BLOB), blob.end());
    return true;
}

void EcdhP256::reset() {
    if (key_) BCryptDestroyKey(key_);
    if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    key_ = nullptr;
    alg_ = nullptr;
    pub_.clear();
}

bool EcdhP256::agree(const Bytes& peerPublic, Bytes& secret) const {
    secret.clear();
    if (!key_ || peerPublic.size() != 65 || peerPublic[0] != 0x04) return false;
    Bytes blob(sizeof(BCRYPT_ECCKEY_BLOB) + 64);
    auto* hdr = reinterpret_cast<BCRYPT_ECCKEY_BLOB*>(blob.data());
    hdr->dwMagic = BCRYPT_ECDH_PUBLIC_P256_MAGIC;
    hdr->cbKey = 32;
    memcpy(blob.data() + sizeof(BCRYPT_ECCKEY_BLOB), peerPublic.data() + 1, 64);
    BCRYPT_KEY_HANDLE peer = nullptr;
    // Импорт проверяет, что точка лежит на кривой: подсунуть «плохой» ключ не выйдет.
    if (!ok(BCryptImportKeyPair(alg_, nullptr, BCRYPT_ECCPUBLIC_BLOB, &peer, blob.data(),
                                static_cast<ULONG>(blob.size()), 0)))
        return false;
    BCRYPT_SECRET_HANDLE agreed = nullptr;
    bool result = false;
    if (ok(BCryptSecretAgreement(key_, peer, &agreed, 0))) {
        Bytes raw(32);
        ULONG n = 0;
        if (ok(BCryptDeriveKey(agreed, BCRYPT_KDF_RAW_SECRET, nullptr, raw.data(), 32, &n, 0)) && n == 32) {
            // Windows отдаёт «сырой» секрет в обратном порядке байт (little-endian).
            secret.assign(raw.rbegin(), raw.rend());
            result = true;
        }
        SecureZeroMemory(raw.data(), raw.size());
        BCryptDestroySecret(agreed);
    }
    BCryptDestroyKey(peer);
    return result;
}

Bytes hmacSha256(const Bytes& key, const Bytes& data) {
    Bytes out(32);
    const NTSTATUS s = BCryptHash(BCRYPT_HMAC_SHA256_ALG_HANDLE, const_cast<PUCHAR>(key.data()),
                                  static_cast<ULONG>(key.size()), const_cast<PUCHAR>(data.data()),
                                  static_cast<ULONG>(data.size()), out.data(), 32);
    if (!ok(s)) out.clear();
    return out;
}

bool equalConstTime(const Bytes& a, const Bytes& b) {
    if (a.size() != b.size() || a.empty()) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < a.size(); ++i) diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    return diff == 0;
}

bool AesGcm::init(const Bytes& key32) {
    reset();
    if (key32.size() != 32) return false;
    if (!ok(BCryptOpenAlgorithmProvider(&alg_, BCRYPT_AES_ALGORITHM, nullptr, 0))) return false;
    if (!ok(BCryptSetProperty(alg_, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                              sizeof(BCRYPT_CHAIN_MODE_GCM), 0)) ||
        !ok(BCryptGenerateSymmetricKey(alg_, &key_, nullptr, 0, const_cast<PUCHAR>(key32.data()), 32, 0))) {
        reset();
        return false;
    }
    return true;
}

void AesGcm::reset() {
    if (key_) BCryptDestroyKey(key_);
    if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    key_ = nullptr;
    alg_ = nullptr;
}

bool AesGcm::seal(uint64_t counter, uint8_t aad, const uint8_t* plain, size_t n, Bytes& out) {
    if (!key_) return false;
    uint8_t nonce[12];
    makeNonce(counter, nonce);
    uint8_t tag[16];
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = nonce;
    info.cbNonce = 12;
    info.pbAuthData = &aad;
    info.cbAuthData = 1;
    info.pbTag = tag;
    info.cbTag = 16;
    out.resize(n + 16);
    uint8_t dummy = 0;
    ULONG written = 0;
    const NTSTATUS s = BCryptEncrypt(key_, n ? const_cast<PUCHAR>(plain) : &dummy, static_cast<ULONG>(n), &info,
                                     nullptr, 0, n ? out.data() : &dummy, static_cast<ULONG>(n), &written, 0);
    if (!ok(s)) return false;
    memcpy(out.data() + n, tag, 16);
    return true;
}

bool AesGcm::open(uint64_t counter, uint8_t aad, const uint8_t* data, size_t n, Bytes& out) {
    if (!key_ || n < 16) return false;
    const size_t len = n - 16;
    uint8_t nonce[12];
    makeNonce(counter, nonce);
    uint8_t tag[16];
    memcpy(tag, data + len, 16);
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = nonce;
    info.cbNonce = 12;
    info.pbAuthData = &aad;
    info.cbAuthData = 1;
    info.pbTag = tag;
    info.cbTag = 16;
    out.resize(len);
    uint8_t dummy = 0;
    ULONG written = 0;
    const NTSTATUS s = BCryptDecrypt(key_, len ? const_cast<PUCHAR>(data) : &dummy, static_cast<ULONG>(len), &info,
                                     nullptr, 0, len ? out.data() : &dummy, static_cast<ULONG>(len), &written, 0);
    return ok(s);
}

bool protect(const Bytes& plain, Bytes& out) {
    DATA_BLOB in{static_cast<DWORD>(plain.size()), const_cast<BYTE*>(plain.data())};
    DATA_BLOB res{};
    if (!CryptProtectData(&in, L"ComboPad", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &res)) return false;
    out.assign(res.pbData, res.pbData + res.cbData);
    LocalFree(res.pbData);
    return true;
}

bool unprotect(const Bytes& data, Bytes& out) {
    DATA_BLOB in{static_cast<DWORD>(data.size()), const_cast<BYTE*>(data.data())};
    DATA_BLOB res{};
    if (!CryptUnprotectData(&in, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &res)) return false;
    out.assign(res.pbData, res.pbData + res.cbData);
    SecureZeroMemory(res.pbData, res.cbData);
    LocalFree(res.pbData);
    return true;
}

bool loadPairing(Pairing& p) {
    p = Pairing{};
    HKEY k = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kPairKey, 0, KEY_READ, &k) != ERROR_SUCCESS) return false;
    auto readStr = [&](const wchar_t* name) {
        wchar_t buf[256] = {};
        DWORD size = sizeof buf - sizeof(wchar_t);
        DWORD type = 0;
        if (RegQueryValueExW(k, name, nullptr, &type, reinterpret_cast<BYTE*>(buf), &size) != ERROR_SUCCESS ||
            type != REG_SZ)
            return std::string();
        std::wstring w(buf);
        std::string s;
        s.reserve(w.size());
        for (wchar_t c : w) s.push_back(static_cast<char>(c < 128 ? c : '?'));  // идентификатор и адрес — ASCII
        return s;
    };
    p.deviceId = readStr(L"DeviceId");
    p.lastIp = readStr(L"LastIp");
    BYTE blob[1024];
    DWORD size = sizeof blob;
    DWORD type = 0;
    if (RegQueryValueExW(k, L"Secret", nullptr, &type, blob, &size) == ERROR_SUCCESS && type == REG_BINARY) {
        Bytes enc(blob, blob + size);
        unprotect(enc, p.secret);
    }
    RegCloseKey(k);
    return p.valid();
}

bool savePairing(const Pairing& p) {
    Bytes enc;
    if (!protect(p.secret, enc)) return false;
    HKEY k = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kPairKey, 0, nullptr, 0, KEY_WRITE, nullptr, &k, nullptr) != ERROR_SUCCESS)
        return false;
    auto writeStr = [&](const wchar_t* name, const std::string& s) {
        std::wstring w(s.begin(), s.end());
        RegSetValueExW(k, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(w.c_str()),
                       static_cast<DWORD>((w.size() + 1) * sizeof(wchar_t)));
    };
    writeStr(L"DeviceId", p.deviceId);
    writeStr(L"LastIp", p.lastIp);
    RegSetValueExW(k, L"Secret", 0, REG_BINARY, enc.data(), static_cast<DWORD>(enc.size()));
    RegCloseKey(k);
    return true;
}

void forgetPairing() { RegDeleteTreeW(HKEY_CURRENT_USER, kPairKey); }

}  // namespace crypto
