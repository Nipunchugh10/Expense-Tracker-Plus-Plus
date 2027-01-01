#include "Vault.h"
#include <algorithm>
#include <cstring>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>

#ifndef STATUS_AUTH_TAG_MISMATCH
#define STATUS_AUTH_TAG_MISMATCH static_cast<NTSTATUS>(0xC000A002L)
#endif

namespace Vault {

namespace {

bool Ok(NTSTATUS s) { return s >= 0; }

// Closes a CNG algorithm handle on scope exit.
struct AlgHandle {
    BCRYPT_ALG_HANDLE h = nullptr;
    ~AlgHandle() { if (h) BCryptCloseAlgorithmProvider(h, 0); }
};
struct KeyHandle {
    BCRYPT_KEY_HANDLE h = nullptr;
    ~KeyHandle() { if (h) BCryptDestroyKey(h); }
};

bool OpenAesGcm(AlgHandle& alg, KeyHandle& key, const unsigned char raw[kKeySize]) {
    if (!Ok(BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_AES_ALGORITHM, nullptr, 0))) return false;
    const wchar_t* mode = BCRYPT_CHAIN_MODE_GCM;
    if (!Ok(BCryptSetProperty(alg.h, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(mode)),
                              static_cast<ULONG>((std::wcslen(mode) + 1) * sizeof(wchar_t)), 0))) {
        return false;
    }
    // Windows 8+ allocates the key object itself when no buffer is given.
    return Ok(BCryptGenerateSymmetricKey(alg.h, &key.h, nullptr, 0, const_cast<PUCHAR>(raw),
                                         static_cast<ULONG>(kKeySize), 0));
}

// CNG takes ULONG sizes; refuse anything that doesn't fit instead of truncating.
bool FitsUlong(std::size_t n) { return n <= 0xFFFFFFFFull; }

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
const char kCrockford[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";   // 32 symbols, no I L O U

} // namespace

// ── SecretKey ─────────────────────────────────────────────────────

SecretKey::SecretKey(SecretKey&& other) noexcept : bytes(other.bytes), set(other.set) {
    other.Wipe();
}

SecretKey& SecretKey::operator=(SecretKey&& other) noexcept {
    if (this != &other) {
        Wipe();
        bytes = other.bytes;
        set = other.set;
        other.Wipe();
    }
    return *this;
}

void SecretKey::Wipe() {
    Vault::Wipe(bytes.data(), bytes.size());
    set = false;
}

// ── Wiping ────────────────────────────────────────────────────────

void Wipe(void* p, std::size_t n) {
    if (p && n) SecureZeroMemory(p, n);
}

void Wipe(std::string& s) {
    if (!s.empty()) Wipe(&s[0], s.size());
    s.clear();
}

void Wipe(Bytes& b) {
    if (!b.empty()) Wipe(b.data(), b.size());
    b.clear();
}

// ── Random, PBKDF2 ────────────────────────────────────────────────

bool RandomBytes(unsigned char* out, std::size_t n) {
    if (n == 0) return true;
    if (!out || !FitsUlong(n)) return false;
    return Ok(BCryptGenRandom(nullptr, out, static_cast<ULONG>(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG));
}

bool Pbkdf2Sha256(const std::string& password, const Bytes& salt, unsigned long long rounds,
                  unsigned char* out, std::size_t outLen) {
    if (!out || outLen == 0 || rounds == 0 || !FitsUlong(password.size()) || !FitsUlong(salt.size()) || !FitsUlong(outLen))
        return false;
    AlgHandle alg;
    if (!Ok(BCryptOpenAlgorithmProvider(&alg.h, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG))) return false;
    // CNG wants non-const pointers but doesn't modify the inputs. An empty salt/password still needs a valid pointer.
    unsigned char dummy = 0;
    PUCHAR pw = password.empty() ? &dummy : reinterpret_cast<PUCHAR>(const_cast<char*>(password.data()));
    PUCHAR sl = salt.empty() ? &dummy : const_cast<PUCHAR>(salt.data());
    return Ok(BCryptDeriveKeyPBKDF2(alg.h, pw, static_cast<ULONG>(password.size()), sl, static_cast<ULONG>(salt.size()),
                                    rounds, out, static_cast<ULONG>(outLen), 0));
}

bool KeyFromPassword(const std::string& password, const Bytes& salt, unsigned long long rounds, SecretKey& out) {
    out.Wipe();
    if (salt.size() < kSaltSize) return false;
    if (!Pbkdf2Sha256(password, salt, rounds, out.Fill(), kKeySize)) {
        out.Wipe();
        return false;
    }
    return true;
}

bool NewDataKey(SecretKey& out) {
    out.Wipe();
    if (!RandomBytes(out.Fill(), kKeySize)) {
        out.Wipe();
        return false;
    }
    return true;
}

// ── AES-256-GCM ───────────────────────────────────────────────────

bool AesGcmEncrypt(const unsigned char key[kKeySize], const unsigned char nonce[kNonceSize],
                   const unsigned char* plain, std::size_t n, const unsigned char* aad, std::size_t aadLen,
                   unsigned char* cipher, unsigned char tag[kTagSize]) {
    if (!key || !nonce || !tag || !FitsUlong(n) || !FitsUlong(aadLen) || (n && (!plain || !cipher))) return false;
    AlgHandle alg;
    KeyHandle k;
    if (!OpenAesGcm(alg, k, key)) return false;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = const_cast<PUCHAR>(nonce);
    info.cbNonce = static_cast<ULONG>(kNonceSize);
    info.pbAuthData = aadLen ? const_cast<PUCHAR>(aad) : nullptr;
    info.cbAuthData = static_cast<ULONG>(aadLen);
    info.pbTag = tag;
    info.cbTag = static_cast<ULONG>(kTagSize);
    ULONG written = 0;
    unsigned char dummy = 0;
    NTSTATUS s = BCryptEncrypt(k.h, n ? const_cast<PUCHAR>(plain) : &dummy, static_cast<ULONG>(n), &info, nullptr, 0,
                               n ? cipher : &dummy, static_cast<ULONG>(n), &written, 0);
    return Ok(s) && written == n;
}

bool AesGcmDecrypt(const unsigned char key[kKeySize], const unsigned char nonce[kNonceSize],
                   const unsigned char* cipher, std::size_t n, const unsigned char* aad, std::size_t aadLen,
                   const unsigned char tag[kTagSize], unsigned char* plain) {
    if (!key || !nonce || !tag || !FitsUlong(n) || !FitsUlong(aadLen) || (n && (!plain || !cipher))) return false;
    AlgHandle alg;
    KeyHandle k;
    if (!OpenAesGcm(alg, k, key)) return false;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = const_cast<PUCHAR>(nonce);
    info.cbNonce = static_cast<ULONG>(kNonceSize);
    info.pbAuthData = aadLen ? const_cast<PUCHAR>(aad) : nullptr;
    info.cbAuthData = static_cast<ULONG>(aadLen);
    info.pbTag = const_cast<PUCHAR>(tag);
    info.cbTag = static_cast<ULONG>(kTagSize);
    ULONG written = 0;
    unsigned char dummy = 0;
    NTSTATUS s = BCryptDecrypt(k.h, n ? const_cast<PUCHAR>(cipher) : &dummy, static_cast<ULONG>(n), &info, nullptr, 0,
                               n ? plain : &dummy, static_cast<ULONG>(n), &written, 0);
    // STATUS_AUTH_TAG_MISMATCH: wrong key, wrong context or changed data.
    return Ok(s) && written == n;
}

bool Seal(const SecretKey& key, const unsigned char* plain, std::size_t n, const std::string& context, Bytes& sealed) {
    sealed.clear();
    if (key.Empty() || (n && !plain) || n > 0xFFFFFFFFull - kNonceSize - kTagSize) return false;
    sealed.resize(kNonceSize + n + kTagSize);
    unsigned char* nonce = sealed.data();
    if (!RandomBytes(nonce, kNonceSize) ||
        !AesGcmEncrypt(key.Data(), nonce, plain, n, reinterpret_cast<const unsigned char*>(context.data()), context.size(),
                       sealed.data() + kNonceSize, sealed.data() + kNonceSize + n)) {
        Wipe(sealed);
        return false;
    }
    return true;
}

bool Seal(const SecretKey& key, const std::string& plain, const std::string& context, Bytes& sealed) {
    return Seal(key, reinterpret_cast<const unsigned char*>(plain.data()), plain.size(), context, sealed);
}

bool Open(const SecretKey& key, const Bytes& sealed, const std::string& context, Bytes& plain) {
    Wipe(plain);
    if (key.Empty() || sealed.size() < kNonceSize + kTagSize) return false;
    const std::size_t n = sealed.size() - kNonceSize - kTagSize;
    plain.resize(n);
    if (!AesGcmDecrypt(key.Data(), sealed.data(), sealed.data() + kNonceSize, n,
                       reinterpret_cast<const unsigned char*>(context.data()), context.size(),
                       sealed.data() + kNonceSize + n, plain.data())) {
        Wipe(plain);   // never hand out unauthenticated data
        return false;
    }
    return true;
}

bool Open(const SecretKey& key, const Bytes& sealed, const std::string& context, std::string& plain) {
    Bytes bytes;
    bool ok = Open(key, sealed, context, bytes);
    Wipe(plain);
    if (ok) plain.assign(bytes.begin(), bytes.end());
    Wipe(bytes);
    return ok;
}

// ── Key wrapping ──────────────────────────────────────────────────

static const char kWrapContext[] = "ETPP key wrap v1";

bool WrapKey(const SecretKey& lockKey, const SecretKey& dataKey, Bytes& wrapped) {
    if (dataKey.Empty()) return false;
    return Seal(lockKey, dataKey.Data(), kKeySize, kWrapContext, wrapped);
}

bool UnwrapKey(const SecretKey& lockKey, const Bytes& wrapped, SecretKey& dataKey) {
    dataKey.Wipe();
    Bytes raw;
    if (!Open(lockKey, wrapped, kWrapContext, raw) || raw.size() != kKeySize) {
        Wipe(raw);
        return false;
    }
    std::memcpy(dataKey.Fill(), raw.data(), kKeySize);
    Wipe(raw);
    return true;
}

// ── Recovery key ──────────────────────────────────────────────────

std::string NewRecoveryKey() {
    unsigned char raw[15];   // 120 bits = 24 symbols of 5 bits
    if (!RandomBytes(raw, sizeof(raw))) return std::string();
    std::string symbols;
    unsigned buffer = 0;
    int bits = 0;
    for (unsigned char b : raw) {
        buffer = (buffer << 8) | b;
        bits += 8;
        while (bits >= 5) {
            symbols += kCrockford[(buffer >> (bits - 5)) & 31u];
            bits -= 5;
        }
    }
    Wipe(raw, sizeof(raw));
    Wipe(&buffer, sizeof(buffer));   // leftover random bits
    std::string shown;
    for (std::size_t i = 0; i < symbols.size(); i++) {
        if (i && i % 4 == 0) shown += '-';
        shown += symbols[i];
    }
    Wipe(symbols);
    return shown;
}

bool NormalizeRecoveryKey(const std::string& typed, std::string& out) {
    out.clear();
    for (char c : typed) {
        if (c == '-' || c == ' ' || c == '\t') continue;
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        if (!std::strchr(kCrockford, c) || c == '\0') {
            Wipe(out);
            return false;
        }
        out += c;
        if (out.size() > 24) {
            Wipe(out);
            return false;
        }
    }
    if (out.size() != 24) {
        Wipe(out);
        return false;
    }
    return true;
}

bool KeyFromRecoveryKey(const std::string& normalized, const Bytes& salt, SecretKey& out) {
    std::string check;
    if (!NormalizeRecoveryKey(normalized, check) || check != normalized) {
        Wipe(check);
        out.Wipe();
        return false;
    }
    Wipe(check);
    return KeyFromPassword(normalized, salt, kRecoveryRounds, out);
}

std::size_t PasswordLength(const std::string& utf8) {
    // Count lead bytes only (continuation bytes look like 10xxxxxx).
    return static_cast<std::size_t>(std::count_if(utf8.begin(), utf8.end(), [](char c) {
        return (static_cast<unsigned char>(c) & 0xC0) != 0x80;
    }));
}

// ── Base64 ────────────────────────────────────────────────────────

std::string ToBase64(const Bytes& data) {
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    std::size_t i = 0;
    for (; i + 2 < data.size(); i += 3) {
        unsigned v = (data[i] << 16) | (data[i + 1] << 8) | data[i + 2];
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += kB64[(v >> 6) & 63];
        out += kB64[v & 63];
    }
    if (i < data.size()) {
        unsigned v = data[i] << 16;
        if (i + 1 < data.size()) v |= data[i + 1] << 8;
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        out += i + 1 < data.size() ? kB64[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

bool FromBase64(const std::string& text, Bytes& out) {
    out.clear();
    if (text.size() % 4 != 0) return false;
    auto value = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '+') return 62;
        if (c == '/') return 63;
        return -1;
    };
    out.reserve(text.size() / 4 * 3);
    for (std::size_t i = 0; i < text.size(); i += 4) {
        const bool last = i + 4 == text.size();
        int a = value(text[i]), b = value(text[i + 1]);
        int c = text[i + 2] == '=' && last ? -2 : value(text[i + 2]);
        int d = text[i + 3] == '=' && last ? -2 : value(text[i + 3]);
        if (a < 0 || b < 0 || c == -1 || d == -1 || (c == -2 && d != -2)) {
            out.clear();
            return false;
        }
        unsigned v = (static_cast<unsigned>(a) << 18) | (static_cast<unsigned>(b) << 12) |
                     (c >= 0 ? static_cast<unsigned>(c) << 6 : 0u) | (d >= 0 ? static_cast<unsigned>(d) : 0u);
        out.push_back(static_cast<unsigned char>((v >> 16) & 0xFF));
        if (c >= 0) out.push_back(static_cast<unsigned char>((v >> 8) & 0xFF));
        if (d >= 0) out.push_back(static_cast<unsigned char>(v & 0xFF));
    }
    return true;
}

} // namespace Vault
