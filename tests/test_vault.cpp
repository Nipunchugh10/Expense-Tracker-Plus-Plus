// Encryption core (release 2.1): published test vectors, round trips, and failure cases.
#include "TestFramework.h"
#include "Vault.h"
#include <cstring>
#include <set>
#include <string>

namespace {

Vault::Bytes Hex(const std::string& hex) {
    Vault::Bytes out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        out.push_back(static_cast<unsigned char>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    }
    return out;
}

std::string ToHex(const unsigned char* p, std::size_t n) {
    static const char d[] = "0123456789abcdef";
    std::string s;
    for (std::size_t i = 0; i < n; i++) {
        s += d[p[i] >> 4];
        s += d[p[i] & 15];
    }
    return s;
}

Vault::Bytes Salt() {
    Vault::Bytes s(Vault::kSaltSize);
    Vault::RandomBytes(s.data(), s.size());
    return s;
}

} // namespace

TEST_CASE("PBKDF2-HMAC-SHA256 matches the published test vectors") {
    unsigned char out[32];
    const Vault::Bytes salt = {'s', 'a', 'l', 't'};
    REQUIRE(Vault::Pbkdf2Sha256("password", salt, 1, out, 32));
    CHECK(ToHex(out, 32) == "120fb6cffcf8b32c43e7225256c4f837a86548c92ccc35480805987cb70be17b");
    REQUIRE(Vault::Pbkdf2Sha256("password", salt, 2, out, 32));
    CHECK(ToHex(out, 32) == "ae4d0c95af6b46d32d0adff928f06dd02a303f8ef3c251dfd6e2d85a95474c43");
    REQUIRE(Vault::Pbkdf2Sha256("password", salt, 4096, out, 32));
    CHECK(ToHex(out, 32) == "c5e478d59288c841aa530db6845c4c8d962893a001ce4e11a4963873aa98134a");
    // RFC 7914, section 11.
    unsigned char out64[64];
    REQUIRE(Vault::Pbkdf2Sha256("passwd", salt, 1, out64, 64));
    CHECK(ToHex(out64, 64) ==
          "55ac046e56e3089fec1691c22544b605f94185216dde0465e68b9d57c20dacbc"
          "49ca9cccf179b645991664b39d77ef317c71b845b1e30bd509112041d3a19783");
}

TEST_CASE("AES-256-GCM matches the published test vectors (McGrew and Viega, cases 13-15)") {
    Vault::Bytes zeroKey(32, 0), zeroNonce(12, 0);
    unsigned char tag[16];

    // Case 13: empty plaintext.
    REQUIRE(Vault::AesGcmEncrypt(zeroKey.data(), zeroNonce.data(), nullptr, 0, nullptr, 0, nullptr, tag));
    CHECK(ToHex(tag, 16) == "530f8afbc74536b9a963b4f1c4cb738b");

    // Case 14: one zero block.
    Vault::Bytes zeroBlock(16, 0), cipher(16);
    REQUIRE(Vault::AesGcmEncrypt(zeroKey.data(), zeroNonce.data(), zeroBlock.data(), 16, nullptr, 0, cipher.data(), tag));
    CHECK(ToHex(cipher.data(), 16) == "cea7403d4d606b6e074ec5d3baf39d18");
    CHECK(ToHex(tag, 16) == "d0d1c8a799996bf0265b98b5d48ab919");

    // Case 15: four blocks.
    Vault::Bytes key = Hex("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308");
    Vault::Bytes nonce = Hex("cafebabefacedbaddecaf888");
    Vault::Bytes plain = Hex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                             "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255");
    Vault::Bytes c15(plain.size());
    REQUIRE(Vault::AesGcmEncrypt(key.data(), nonce.data(), plain.data(), plain.size(), nullptr, 0, c15.data(), tag));
    CHECK(ToHex(c15.data(), c15.size()) ==
          "522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa"
          "8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662898015ad");
    CHECK(ToHex(tag, 16) == "b094dac5d93471bdec1a502270e3cc6c");

    // And it decrypts back; a changed tag is refused.
    Vault::Bytes back(plain.size());
    CHECK(Vault::AesGcmDecrypt(key.data(), nonce.data(), c15.data(), c15.size(), nullptr, 0, tag, back.data()));
    CHECK(back == plain);
    tag[0] ^= 1;
    CHECK(!Vault::AesGcmDecrypt(key.data(), nonce.data(), c15.data(), c15.size(), nullptr, 0, tag, back.data()));
}

TEST_CASE("Sealed data opens only with the right key and context, and any changed byte is refused") {
    Vault::SecretKey key, other;
    REQUIRE(Vault::NewDataKey(key));
    REQUIRE(Vault::NewDataKey(other));
    const std::string secret = "{\"description\":\"Salary\",\"amount\":85000}";

    Vault::Bytes sealed;
    REQUIRE(Vault::Seal(key, secret, "ledger:abc", sealed));
    CHECK(sealed.size() == secret.size() + Vault::kNonceSize + Vault::kTagSize);
    // The readable text is nowhere in the sealed bytes.
    CHECK(std::string(sealed.begin(), sealed.end()).find("Salary") == std::string::npos);

    std::string plain;
    CHECK(Vault::Open(key, sealed, "ledger:abc", plain));
    CHECK(plain == secret);

    CHECK(!Vault::Open(other, sealed, "ledger:abc", plain));   // wrong key
    CHECK(plain.empty());
    CHECK(!Vault::Open(key, sealed, "ledger:xyz", plain));     // another person's file
    for (std::size_t i : {std::size_t(0), std::size_t(15), sealed.size() - 1}) {   // nonce, body, tag
        Vault::Bytes changed = sealed;
        changed[i] ^= 0x01;
        CHECK(!Vault::Open(key, changed, "ledger:abc", plain));
    }
    Vault::Bytes cut(sealed.begin(), sealed.end() - 1);
    CHECK(!Vault::Open(key, cut, "ledger:abc", plain));
    CHECK(!Vault::Open(key, Vault::Bytes(5, 0), "ledger:abc", plain));

    // Same data sealed twice looks different (fresh nonce each time).
    Vault::Bytes again;
    REQUIRE(Vault::Seal(key, secret, "ledger:abc", again));
    CHECK(again != sealed);

    // Empty data works too.
    REQUIRE(Vault::Seal(key, std::string(), "empty", sealed));
    CHECK(Vault::Open(key, sealed, "empty", plain));
    CHECK(plain.empty());

    // An empty (wiped) key refuses to work.
    Vault::SecretKey none;
    CHECK(!Vault::Seal(none, secret, "x", sealed));
}

TEST_CASE("The data key opens with the password or the recovery key, and with nothing else") {
    Vault::SecretKey dataKey;
    REQUIRE(Vault::NewDataKey(dataKey));
    const Vault::Bytes pwSalt = Salt(), rkSalt = Salt();
    // Few rounds keep the test fast; the account code uses kPasswordRounds.
    Vault::SecretKey pwKey;
    REQUIRE(Vault::KeyFromPassword("correct horse", pwSalt, 1000, pwKey));
    Vault::Bytes byPassword;
    REQUIRE(Vault::WrapKey(pwKey, dataKey, byPassword));

    const std::string recovery = Vault::NewRecoveryKey();
    std::string normalized;
    REQUIRE(Vault::NormalizeRecoveryKey(recovery, normalized));
    Vault::SecretKey rkKey;
    REQUIRE(Vault::KeyFromRecoveryKey(normalized, rkSalt, rkKey));
    Vault::Bytes byRecovery;
    REQUIRE(Vault::WrapKey(rkKey, dataKey, byRecovery));

    Vault::SecretKey opened;
    Vault::SecretKey again;
    REQUIRE(Vault::KeyFromPassword("correct horse", pwSalt, 1000, again));
    CHECK(Vault::UnwrapKey(again, byPassword, opened));
    CHECK(std::memcmp(opened.Data(), dataKey.Data(), Vault::kKeySize) == 0);

    REQUIRE(Vault::KeyFromRecoveryKey(normalized, rkSalt, again));
    CHECK(Vault::UnwrapKey(again, byRecovery, opened));
    CHECK(std::memcmp(opened.Data(), dataKey.Data(), Vault::kKeySize) == 0);

    // Wrong password, password with different case, same password but other salt: all refused.
    for (const char* wrong : {"correct horsE", "Correct horse", "correct horse "}) {
        REQUIRE(Vault::KeyFromPassword(wrong, pwSalt, 1000, again));
        CHECK(!Vault::UnwrapKey(again, byPassword, opened));
        CHECK(opened.Empty());
    }
    REQUIRE(Vault::KeyFromPassword("correct horse", rkSalt, 1000, again));
    CHECK(!Vault::UnwrapKey(again, byPassword, opened));
    // The password key doesn't open the recovery copy.
    CHECK(!Vault::UnwrapKey(pwKey, byRecovery, opened));

    // A salt that is too short is refused.
    CHECK(!Vault::KeyFromPassword("correct horse", Vault::Bytes(4, 1), 1000, again));
}

TEST_CASE("Recovery keys are random, readable, and forgiving to type") {
    std::set<std::string> seen;
    for (int i = 0; i < 50; i++) {
        std::string k = Vault::NewRecoveryKey();
        REQUIRE(k.size() == 29);   // 6 groups of 4 + 5 dashes
        for (std::size_t j = 0; j < k.size(); j++) {
            if (j % 5 == 4) CHECK(k[j] == '-');
            else CHECK(std::strchr("0123456789ABCDEFGHJKMNPQRSTVWXYZ", k[j]) != nullptr);
        }
        seen.insert(k);
    }
    CHECK(seen.size() == 50);

    std::string out;
    CHECK(Vault::NormalizeRecoveryKey("k7qm-29xd-p14r-8wzn-abcd-efgh", out));
    CHECK(out == "K7QM29XDP14R8WZNABCDEFGH");
    // O typed for 0, I or L typed for 1, spaces instead of dashes.
    CHECK(Vault::NormalizeRecoveryKey("K7QM 29XD PI4R 8WZN ABCD EFGH", out));
    CHECK(out == "K7QM29XDP14R8WZNABCDEFGH");
    CHECK(Vault::NormalizeRecoveryKey("OOOO-LLLL-0000-1111-2222-3333", out));
    CHECK(out == "000011110000111122223333");
    // Wrong length or characters: refused.
    CHECK(!Vault::NormalizeRecoveryKey("K7QM-29XD-P14R-8WZN-ABCD", out));
    CHECK(!Vault::NormalizeRecoveryKey("K7QM-29XD-P14R-8WZN-ABCD-EFGHJ", out));
    CHECK(!Vault::NormalizeRecoveryKey("K7QM-29XD-P14R-8WZN-ABCD-EFG!", out));
    CHECK(!Vault::NormalizeRecoveryKey("K7QM-29XD-P14R-8WZN-ABCD-EFGU", out));   // U is not used
    CHECK(!Vault::NormalizeRecoveryKey("", out));
    CHECK(out.empty());
}

TEST_CASE("Keys wipe themselves and moving a key leaves no copy behind") {
    Vault::SecretKey a;
    REQUIRE(Vault::NewDataKey(a));
    Vault::SecretKey b(std::move(a));
    CHECK(a.Empty());
    CHECK(!b.Empty());
    const unsigned char* p = b.Data();
    bool anyNonZero = false;
    for (std::size_t i = 0; i < Vault::kKeySize; i++) anyNonZero = anyNonZero || p[i] != 0;
    CHECK(anyNonZero);
    b.Wipe();
    CHECK(b.Empty());
    bool allZero = true;
    for (std::size_t i = 0; i < Vault::kKeySize; i++) allZero = allZero && b.Data()[i] == 0;
    CHECK(allZero);

    std::string pw = "secret password";
    Vault::Wipe(pw);
    CHECK(pw.empty());
}

TEST_CASE("Password length counts characters, not bytes") {
    CHECK(Vault::PasswordLength("abcdefgh") == 8);
    CHECK(Vault::PasswordLength("\xE0\xA4\xA8\xE0\xA4\xAE\xE0\xA4\xB8\xE0\xA5\x8D\xE0\xA4\xA4\xE0\xA5\x87") == 6);   // नमस्ते
    CHECK(Vault::PasswordLength("\xE2\x82\xB9" "1234567") == 8);   // ₹1234567
    CHECK(Vault::PasswordLength("") == 0);
}

TEST_CASE("Base64 round-trips every length and refuses malformed text") {
    for (std::size_t n = 0; n < 40; n++) {
        Vault::Bytes data(n);
        Vault::RandomBytes(data.data(), n);
        Vault::Bytes back;
        CHECK(Vault::FromBase64(Vault::ToBase64(data), back));
        CHECK(back == data);
    }
    Vault::Bytes out;
    CHECK(Vault::ToBase64(Vault::Bytes{'M', 'a', 'n'}) == "TWFu");
    CHECK(Vault::ToBase64(Vault::Bytes{'M', 'a'}) == "TWE=");
    CHECK(Vault::ToBase64(Vault::Bytes{'M'}) == "TQ==");
    CHECK(!Vault::FromBase64("TWF", out));
    CHECK(!Vault::FromBase64("TW=u", out));
    CHECK(!Vault::FromBase64("T*Fu", out));
    CHECK(!Vault::FromBase64("TQ==TWFu", out));   // padding only at the end
}
