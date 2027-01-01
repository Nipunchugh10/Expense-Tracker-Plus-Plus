#pragma once
#include <array>
#include <cstddef>
#include <string>
#include <vector>

// Encryption building blocks for logins and encrypted files (release 2.1).
//
// Only Windows' own cryptography (CNG, bcrypt.dll) is used:
//   - random bytes:      BCryptGenRandom (system RNG)
//   - password -> key:   PBKDF2-HMAC-SHA256 with a random 16-byte salt
//   - encryption:        AES-256-GCM, which also detects any change to the data
//
// A person's files are encrypted with a random "data key". That key is stored only
// "wrapped" (encrypted) by a key made from the password, and again by a key made from
// the recovery key, so either one opens it. Passwords and keys are never written to disk
// in readable form, and keys are wiped from memory when no longer needed.
namespace Vault {

using Bytes = std::vector<unsigned char>;

constexpr std::size_t kKeySize = 32;     // AES-256
constexpr std::size_t kSaltSize = 16;
constexpr std::size_t kNonceSize = 12;   // GCM standard nonce
constexpr std::size_t kTagSize = 16;     // GCM authentication tag
constexpr unsigned kPasswordRounds = 600000;   // PBKDF2-SHA256 (OWASP 2023 recommendation)
constexpr unsigned kRecoveryRounds = 10000;    // the recovery key is already long and random
constexpr std::size_t kMinPasswordLength = 8;  // characters (UTF-8 code points)

// A 256-bit key that wipes itself. Move-only, so no stray copies stay in memory.
class SecretKey {
public:
    SecretKey() = default;
    ~SecretKey() { Wipe(); }
    SecretKey(const SecretKey&) = delete;
    SecretKey& operator=(const SecretKey&) = delete;
    SecretKey(SecretKey&& other) noexcept;
    SecretKey& operator=(SecretKey&& other) noexcept;

    bool Empty() const { return !set; }
    const unsigned char* Data() const { return bytes.data(); }
    unsigned char* Fill() { set = true; return bytes.data(); }   // caller writes kKeySize bytes
    void Wipe();

private:
    std::array<unsigned char, kKeySize> bytes{};
    bool set = false;
};

// Overwrites memory so a secret can't be read back later (not optimised away).
void Wipe(void* p, std::size_t n);
void Wipe(std::string& s);
void Wipe(Bytes& b);

// Cryptographically secure random bytes. False only if Windows' RNG fails.
bool RandomBytes(unsigned char* out, std::size_t n);

// PBKDF2-HMAC-SHA256 (exposed for the published test vectors).
bool Pbkdf2Sha256(const std::string& password, const Bytes& salt, unsigned long long rounds,
                  unsigned char* out, std::size_t outLen);

// Key from a password. `rounds` is stored with the account so it can be raised later.
bool KeyFromPassword(const std::string& password, const Bytes& salt, unsigned long long rounds, SecretKey& out);

// A new random data key.
bool NewDataKey(SecretKey& out);

// AES-256-GCM. Sealed format: nonce (12) | ciphertext | tag (16). A fresh random nonce is used
// every time. `context` is authenticated but not stored: decrypting with a different context
// fails, so one file can't be passed off as another (e.g. another person's ledger).
bool Seal(const SecretKey& key, const unsigned char* plain, std::size_t n, const std::string& context, Bytes& sealed);
bool Seal(const SecretKey& key, const std::string& plain, const std::string& context, Bytes& sealed);
// False for a wrong key, a wrong context, or any changed byte; `plain` is then left empty.
bool Open(const SecretKey& key, const Bytes& sealed, const std::string& context, Bytes& plain);
bool Open(const SecretKey& key, const Bytes& sealed, const std::string& context, std::string& plain);

// Raw AES-256-GCM with a given nonce (for the published test vectors only).
bool AesGcmEncrypt(const unsigned char key[kKeySize], const unsigned char nonce[kNonceSize],
                   const unsigned char* plain, std::size_t n, const unsigned char* aad, std::size_t aadLen,
                   unsigned char* cipher, unsigned char tag[kTagSize]);
bool AesGcmDecrypt(const unsigned char key[kKeySize], const unsigned char nonce[kNonceSize],
                   const unsigned char* cipher, std::size_t n, const unsigned char* aad, std::size_t aadLen,
                   const unsigned char tag[kTagSize], unsigned char* plain);

// Data key locked with another key (password key or recovery key).
bool WrapKey(const SecretKey& lockKey, const SecretKey& dataKey, Bytes& wrapped);
bool UnwrapKey(const SecretKey& lockKey, const Bytes& wrapped, SecretKey& dataKey);

// Recovery key: 24 characters (120 random bits) shown as XXXX-XXXX-XXXX-XXXX-XXXX-XXXX, using
// letters and digits that can't be confused (no I, L, O, U).
std::string NewRecoveryKey();
// Accepts what a person types: any case, spaces or dashes, O for 0 and I/L for 1.
// Returns false unless it is exactly 24 valid characters; `out` is the plain 24 characters.
bool NormalizeRecoveryKey(const std::string& typed, std::string& out);
bool KeyFromRecoveryKey(const std::string& normalized, const Bytes& salt, SecretKey& out);

// Number of characters (UTF-8 code points) in a password.
std::size_t PasswordLength(const std::string& utf8);

// Base64 (standard alphabet, with padding) for storing salts and wrapped keys in JSON.
std::string ToBase64(const Bytes& data);
bool FromBase64(const std::string& text, Bytes& out);

} // namespace Vault
