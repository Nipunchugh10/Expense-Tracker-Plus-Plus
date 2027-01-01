// Logins (release 2.1): create, log in, forgot password, change password, delete, several people.
#include "TestFramework.h"
#include "TestHelpers.h"
#include "Accounts.h"
#include "AtomicFile.h"
#include <algorithm>
#include <cctype>
#include <cstring>
#include <fstream>

namespace fs = std::filesystem;

namespace {
// Few PBKDF2 rounds keep the tests fast; the app uses Vault::kPasswordRounds.
constexpr unsigned kTestRounds = 1000;

std::string ReadText(const fs::path& p) {
    std::string s;
    ReadWholeFile(p, s);
    return s;
}
} // namespace

TEST_CASE("Login IDs and passwords follow simple rules") {
    std::string id, err;
    CHECK(AccountStore::ValidateLoginId("  Nipun  ", id, err));
    CHECK(id == "Nipun");
    CHECK(!AccountStore::ValidateLoginId("ab", id, err));
    CHECK(!AccountStore::ValidateLoginId("   ", id, err));
    CHECK(!AccountStore::ValidateLoginId(std::string(33, 'x'), id, err));
    CHECK(AccountStore::ValidateLoginId(std::string(32, 'x'), id, err));
    CHECK(AccountStore::ValidateLoginId("\xE0\xA4\xA8\xE0\xA4\xAE\xE0\xA4\xB8", id, err));   // 3 Hindi characters

    CHECK(AccountStore::ValidatePassword("12345678", err));
    CHECK(AccountStore::ValidatePassword("pass word with spaces!", err));
    CHECK(!AccountStore::ValidatePassword("1234567", err));
    CHECK(!AccountStore::ValidatePassword("", err));
    CHECK(!AccountStore::ValidatePassword(std::string(2000, 'a'), err));
}

TEST_CASE("A new login opens with its password, and a wrong ID or password gives the same message") {
    fs::path dir = test::TempDir("accounts_basic");
    AccountStore store(dir / "accounts", kTestRounds);
    CHECK(!store.HasAnyAccount());

    Session s;
    std::string recovery, err;
    REQUIRE(store.Create("Nipun", "my secret pass", s, recovery, err));
    CHECK(s.IsOpen());
    CHECK(s.LoginId() == "Nipun");
    CHECK(recovery.size() == 29);
    CHECK(store.HasAnyAccount());
    CHECK(fs::exists(s.Dir() / "account.json"));

    // Nothing readable about the password or recovery key is stored.
    std::string onDisk = ReadText(s.Dir() / "account.json");
    CHECK(onDisk.find("my secret pass") == std::string::npos);
    std::string rkPlain = recovery;
    rkPlain.erase(std::remove(rkPlain.begin(), rkPlain.end(), '-'), rkPlain.end());
    CHECK(onDisk.find(rkPlain) == std::string::npos);
    CHECK(onDisk.find(recovery) == std::string::npos);
    CHECK(onDisk.find("\"loginId\": \"Nipun\"") != std::string::npos);

    Vault::SecretKey firstKey;
    std::memcpy(firstKey.Fill(), s.DataKey().Data(), Vault::kKeySize);
    s.Close();
    CHECK(!s.IsOpen());

    Session again;
    CHECK(store.Login("nipun", "my secret pass", again, err));   // ID is not case-sensitive
    CHECK(std::memcmp(again.DataKey().Data(), firstKey.Data(), Vault::kKeySize) == 0);
    CHECK(again.LoginId() == "Nipun");

    std::string wrongPw, unknownId;
    Session fail;
    CHECK(!store.Login("Nipun", "My secret pass", fail, wrongPw));
    CHECK(!store.Login("Somebody", "my secret pass", fail, unknownId));
    CHECK(!fail.IsOpen());
    CHECK(wrongPw == unknownId);
    CHECK(wrongPw == AccountStore::kWrongLogin);

    // The same ID can't be used twice (in any case).
    Session dup;
    std::string rk2;
    CHECK(!store.Create("NIPUN", "another password", dup, rk2, err));
    CHECK(rk2.empty());
}

TEST_CASE("Forgot password: the recovery key sets a new password and keeps the same data key") {
    fs::path dir = test::TempDir("accounts_reset");
    AccountStore store(dir / "accounts", kTestRounds);
    Session s;
    std::string recovery, err;
    REQUIRE(store.Create("Asha", "first password", s, recovery, err));
    Vault::SecretKey original;
    std::memcpy(original.Fill(), s.DataKey().Data(), Vault::kKeySize);
    s.Close();

    // Typed sloppily: lower case, spaces instead of dashes.
    std::string typed = recovery;
    for (char& c : typed) c = c == '-' ? ' ' : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    Session reset;
    REQUIRE(store.ResetPassword("asha", typed, "second password", reset, err));
    CHECK(std::memcmp(reset.DataKey().Data(), original.Data(), Vault::kKeySize) == 0);

    Session check;
    CHECK(!store.Login("Asha", "first password", check, err));   // old password no longer works
    CHECK(store.Login("Asha", "second password", check, err));

    // Wrong recovery key, wrong ID, too-short new password: refused.
    std::string wrongKey = recovery;
    wrongKey[0] = wrongKey[0] == 'A' ? 'B' : 'A';
    Session no;
    CHECK(!store.ResetPassword("Asha", wrongKey, "third password", no, err));
    CHECK(!store.ResetPassword("Nobody", recovery, "third password", no, err));
    CHECK(!store.ResetPassword("Asha", recovery, "short", no, err));
    CHECK(store.Login("Asha", "second password", check, err));
}

TEST_CASE("Change password, new recovery key and delete all need the current password") {
    fs::path dir = test::TempDir("accounts_manage");
    AccountStore store(dir / "accounts", kTestRounds);
    Session s;
    std::string recovery, err;
    REQUIRE(store.Create("Ravi", "old password", s, recovery, err));

    CHECK(store.VerifyPassword(s, "old password"));
    CHECK(!store.VerifyPassword(s, "wrong password"));

    CHECK(!store.ChangePassword(s, "wrong password", "new password", err));
    CHECK(!store.ChangePassword(s, "old password", "short", err));
    REQUIRE(store.ChangePassword(s, "old password", "new password", err));
    CHECK(!fs::exists(s.Dir() / "account.json.bak"));   // no copy that the old password could open
    Session t;
    CHECK(!store.Login("Ravi", "old password", t, err));
    CHECK(store.Login("Ravi", "new password", t, err));

    std::string newRecovery;
    CHECK(!store.ReplaceRecoveryKey(s, "old password", newRecovery, err));
    CHECK(newRecovery.empty());
    REQUIRE(store.ReplaceRecoveryKey(s, "new password", newRecovery, err));
    CHECK(newRecovery != recovery);
    Session r;
    CHECK(!store.ResetPassword("Ravi", recovery, "third password", r, err));     // old key stopped working
    CHECK(store.ResetPassword("Ravi", newRecovery, "third password", r, err));

    fs::path folder = r.Dir();
    CHECK(!store.Delete(r, "new password", err));
    CHECK(fs::exists(folder));
    REQUIRE(store.Delete(r, "third password", err));
    CHECK(!fs::exists(folder));
    CHECK(!r.IsOpen());
    CHECK(!store.HasAnyAccount());
}

TEST_CASE("Several people on one PC have separate logins and keys") {
    fs::path dir = test::TempDir("accounts_family");
    AccountStore store(dir / "accounts", kTestRounds);
    Session a, b;
    std::string ra, rb, err;
    REQUIRE(store.Create("Mum", "mum password", a, ra, err));
    REQUIRE(store.Create("Dad", "dad password", b, rb, err));
    CHECK(a.Dir() != b.Dir());
    CHECK(std::memcmp(a.DataKey().Data(), b.DataKey().Data(), Vault::kKeySize) != 0);
    CHECK(ra != rb);
    CHECK(a.Context("ledger") != b.Context("ledger"));

    auto list = store.List();
    REQUIRE(list.size() == 2);
    CHECK(list[0].loginId == "Dad");
    CHECK(list[1].loginId == "Mum");

    // One person's password or recovery key doesn't open the other's login.
    Session x;
    CHECK(!store.Login("Dad", "mum password", x, err));
    CHECK(!store.ResetPassword("Dad", ra, "taking over", x, err));

    // A file encrypted for Mum doesn't open as Dad's, even with Mum's key (different context).
    Vault::Bytes sealed;
    REQUIRE(Vault::Seal(a.DataKey(), std::string("mum's ledger"), a.Context("ledger"), sealed));
    std::string plain;
    CHECK(!Vault::Open(a.DataKey(), sealed, b.Context("ledger"), plain));
    CHECK(Vault::Open(a.DataKey(), sealed, a.Context("ledger"), plain));
}

TEST_CASE("Damaged or hostile account files are ignored, never crash, and never weaken a login") {
    fs::path dir = test::TempDir("accounts_hostile");
    AccountStore store(dir / "accounts", kTestRounds);
    Session s;
    std::string rk, err;
    REQUIRE(store.Create("Real", "real password", s, rk, err));
    const std::string good = ReadText(s.Dir() / "account.json");

    auto writeAccount = [&](const std::string& folder, const std::string& text) {
        fs::create_directories(dir / "accounts" / folder);
        std::ofstream(dir / "accounts" / folder / "account.json", std::ios::binary) << text;
    };
    writeAccount("not-a-folder-id", good);                         // wrong folder name
    writeAccount(std::string(32, 'a'), "{ not json");               // broken JSON
    writeAccount(std::string(32, 'b'), "[]");                       // wrong shape
    std::string huge = good;                                        // freezing round count
    huge.replace(huge.find("\"rounds\": 1000"), std::strlen("\"rounds\": 1000"), "\"rounds\": 99999999999");
    writeAccount(std::string(32, 'c'), huge);
    std::string weak = good;                                        // weakened round count
    weak.replace(weak.find("\"rounds\": 1000"), std::strlen("\"rounds\": 1000"), "\"rounds\": 1");
    writeAccount(std::string(32, 'd'), weak);

    auto list = store.List();
    REQUIRE(list.size() == 1);
    CHECK(list[0].loginId == "Real");
    Session t;
    CHECK(store.Login("Real", "real password", t, err));

    // A changed byte in the stored key means the login can't open (instead of opening wrong data).
    std::string tampered = good;
    size_t pos = tampered.find("\"keyByPassword\": \"") + std::strlen("\"keyByPassword\": \"");
    tampered[pos] = tampered[pos] == 'A' ? 'B' : 'A';
    std::ofstream(s.Dir() / "account.json", std::ios::binary) << tampered;
    CHECK(!store.Login("Real", "real password", t, err));
}
