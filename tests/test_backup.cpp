// Encrypted personal backups (release 2.1).
#include "TestFramework.h"
#include "TestHelpers.h"
#include "Accounts.h"
#include "AutoCategorizer.h"
#include "Backup.h"
#include "ExpenseTracker.h"
#include "JsonIO.h"
#include "SecureFile.h"
#include "Settings.h"
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;

namespace {
constexpr unsigned kTestRounds = 1000;

std::string FullBackupJson(const ExpenseTracker& t) {
    Settings settings;
    settings.theme = "TokyoNight";
    AutoCategorizer rules;
    rules.ResetToDefaults();
    return JsonIO::SerializeFullBackup(t, settings, rules, Date{2026, 12, 1});
}

void Fill(ExpenseTracker& t) {
    t.AddExpense(test::MakeExpense("Rent for flat 4B", 22000, Date{2026, 11, 1}, "Housing"));
    t.AddExpense(test::MakeExpense("Salary November", 85000, Date{2026, 11, 1}, "Salary", "INR", TransactionType::Income));
}
} // namespace

TEST_CASE("A backup opens with its password or recovery key, on any PC, and restores everything") {
    fs::path dir = test::TempDir("backup_roundtrip");
    AccountStore store(dir / "accounts", kTestRounds);
    Session s;
    std::string recovery, err;
    REQUIRE(store.Create("Nipun", "my secret pass", s, recovery, err));
    ExpenseTracker t;
    Fill(t);
    const std::string original = FullBackupJson(t);
    const fs::path file = dir / "my.etppbackup";
    REQUIRE(Backup::Write(store, s, original, "2026-12-01", file).ok);

    const std::string text = test::ReadText(file);
    CHECK(Backup::LooksLikeBackup(text.substr(0, 4096)));
    for (const char* secret : {"Rent for flat 4B", "Salary", "Housing", "TokyoNight", "my secret pass"}) {
        CHECK(text.find(secret) == std::string::npos);
    }
    Backup::Info info;
    REQUIRE(Backup::ReadInfo(text, info));
    CHECK(info.loginId == "Nipun");
    CHECK(info.createdAt == "2026-12-01");

    // "Another PC": no AccountStore or session needed, only the file and the password.
    std::string json;
    REQUIRE(Backup::Open(text, "my secret pass", json).ok);
    CHECK(json == original);
    REQUIRE(Backup::Open(text, recovery, json).ok);   // the recovery key works too
    CHECK(json == original);

    LedgerData data;
    JsonIO::LoadReport rep;
    JsonIO::BackupExtras extras;
    REQUIRE(JsonIO::ParseBackupText(json, data, rep, extras).ok);
    CHECK(extras.isFullBackup);
    CHECK(extras.theme == "TokyoNight");
    CHECK(extras.hasRules);
    CHECK(data.expenses.size() == 2);
}

TEST_CASE("A backup is refused with a wrong password, a changed byte, or another login's keys") {
    fs::path dir = test::TempDir("backup_refuse");
    AccountStore store(dir / "accounts", kTestRounds);
    Session mum, dad;
    std::string rkMum, rkDad, err;
    REQUIRE(store.Create("Mum", "mum password", mum, rkMum, err));
    REQUIRE(store.Create("Dad", "dad password", dad, rkDad, err));
    ExpenseTracker t;
    Fill(t);
    REQUIRE(Backup::Write(store, mum, FullBackupJson(t), "2026-12-01", dir / "mum.etppbackup").ok);
    REQUIRE(Backup::Write(store, dad, FullBackupJson(t), "2026-12-01", dir / "dad.etppbackup").ok);
    const std::string mumText = test::ReadText(dir / "mum.etppbackup");
    const std::string dadText = test::ReadText(dir / "dad.etppbackup");

    std::string json;
    CHECK(!Backup::Open(mumText, "dad password", json).ok);
    CHECK(json.empty());
    CHECK(!Backup::Open(mumText, rkDad, json).ok);
    CHECK(!Backup::Open(mumText, "Mum password", json).ok);
    CHECK(!Backup::Open(mumText, "", json).ok);

    // One changed character in the encrypted payload.
    std::string changed = mumText;
    size_t pos = changed.find("\"payload\": \"") + 20;
    changed[pos] = changed[pos] == 'A' ? 'B' : 'A';
    CHECK(!Backup::Open(changed, "mum password", json).ok);

    // Dad's account record put into Mum's backup (to open her data with his password): refused.
    std::string swapped = mumText;
    std::string mumRecord = Backup::AccountRecord(mumText), dadRecord = Backup::AccountRecord(dadText);
    REQUIRE(!mumRecord.empty());
    nlohmann::json j = nlohmann::json::parse(mumText);
    j["account"] = dadRecord;
    CHECK(!Backup::Open(j.dump(), "dad password", json).ok);
    CHECK(json.empty());

    // Not a backup at all.
    Backup::Info info;
    CHECK(!Backup::ReadInfo("{\"hello\": 1}", info));
    CHECK(!Backup::ReadInfo("not json", info));
    CHECK(!Backup::Open(JsonIO::Serialize(t), "mum password", json).ok);
}

TEST_CASE("Moving to a new PC: the backup recreates the login with the same password and recovery key") {
    fs::path oldPc = test::TempDir("move_old_pc"), newPc = test::TempDir("move_new_pc");
    AccountStore oldStore(oldPc / "accounts", kTestRounds), newStore(newPc / "accounts", kTestRounds);
    Session s;
    std::string recovery, err;
    REQUIRE(oldStore.Create("Nipun", "my secret pass", s, recovery, err));
    ExpenseTracker t;
    Fill(t);
    REQUIRE(Backup::Write(oldStore, s, FullBackupJson(t), "2026-12-01", oldPc / "me.etppbackup").ok);
    const std::string text = test::ReadText(oldPc / "me.etppbackup");
    const std::string record = Backup::AccountRecord(text);

    bool idTaken = false;
    Session moved;
    CHECK(!newStore.ImportLogin(record, "wrong password", "", moved, err, idTaken));
    CHECK(!newStore.HasAnyAccount());   // nothing created on a wrong password
    REQUIRE(newStore.ImportLogin(record, "my secret pass", "", moved, err, idTaken));
    CHECK(moved.LoginId() == "Nipun");
    CHECK(moved.FolderId() == s.FolderId());

    // The data saved on the new PC opens with the same password and recovery key as before.
    std::string json;
    REQUIRE(Backup::Open(text, "my secret pass", json).ok);
    ExpenseTracker restored;
    LedgerData data;
    JsonIO::LoadReport rep;
    JsonIO::BackupExtras extras;
    REQUIRE(JsonIO::ParseBackupText(json, data, rep, extras).ok);
    restored.ReplaceAll(std::move(data));
    REQUIRE(SecureFile::SaveLedger(moved, restored, moved.Dir() / "ledger.etpp").ok);
    moved.Close();
    Session again;
    REQUIRE(newStore.Login("Nipun", "my secret pass", again, err));
    LedgerData back;
    REQUIRE(SecureFile::LoadLedger(again, again.Dir() / "ledger.etpp", back, rep).ok);
    CHECK(back.expenses.size() == 2);
    again.Close();
    Session viaRecovery;
    CHECK(newStore.ResetPassword("Nipun", recovery, "new pc password", viaRecovery, err));

    // Importing the same backup again: already there.
    Session twice;
    CHECK(!newStore.ImportLogin(record, "my secret pass", "", twice, err, idTaken));
    CHECK(!idTaken);
}

TEST_CASE("Moving to a new PC where the Login ID is already used asks for another ID") {
    fs::path oldPc = test::TempDir("move_clash_old"), newPc = test::TempDir("move_clash_new");
    AccountStore oldStore(oldPc / "accounts", kTestRounds), newStore(newPc / "accounts", kTestRounds);
    Session s, other;
    std::string rk, err;
    REQUIRE(oldStore.Create("Asha", "asha password", s, rk, err));
    REQUIRE(newStore.Create("asha", "someone else", other, rk, err));   // a different Asha on the new PC
    ExpenseTracker t;
    REQUIRE(Backup::Write(oldStore, s, FullBackupJson(t), "2026-12-01", oldPc / "a.etppbackup").ok);
    const std::string record = Backup::AccountRecord(test::ReadText(oldPc / "a.etppbackup"));

    bool idTaken = false;
    Session moved;
    CHECK(!newStore.ImportLogin(record, "asha password", "", moved, err, idTaken));
    CHECK(idTaken);
    CHECK(!newStore.ImportLogin(record, "asha password", "ab", moved, err, idTaken));   // too short
    REQUIRE(newStore.ImportLogin(record, "asha password", "Asha Sharma", moved, err, idTaken));
    CHECK(moved.LoginId() == "Asha Sharma");
    Session x;
    CHECK(newStore.Login("Asha Sharma", "asha password", x, err));
    CHECK(newStore.Login("asha", "someone else", x, err));   // the other Asha is untouched
}

TEST_CASE("A family backup carries every login still encrypted, and each opens only with its own password") {
    fs::path oldPc = test::TempDir("family_old"), newPc = test::TempDir("family_new");
    AccountStore oldStore(oldPc / "accounts", kTestRounds), newStore(newPc / "accounts", kTestRounds);
    Session mum, dad, dadNew;
    std::string rk, err;
    REQUIRE(oldStore.Create("Mum", "mum password", mum, rk, err));
    REQUIRE(oldStore.Create("Dad", "dad password", dad, rk, err));
    ExpenseTracker t;
    Fill(t);
    REQUIRE(SecureFile::SaveLedger(mum, t, mum.Dir() / "ledger.etpp").ok);
    REQUIRE(newStore.Create("Dad", "new pc dad", dadNew, rk, err));   // a "Dad" already on the new PC

    int count = 0;
    REQUIRE(Backup::WriteFamily(oldStore, "2026-12-01", oldPc / "family.etppfamily", count).ok);
    CHECK(count == 2);
    const std::string text = test::ReadText(oldPc / "family.etppfamily");
    CHECK(Backup::LooksLikeFamily(text.substr(0, 4096)));
    CHECK(text.find("Rent for flat 4B") == std::string::npos);
    CHECK(text.find("mum password") == std::string::npos);

    Backup::FamilyResult res;
    REQUIRE(Backup::AddFamily(text, newStore, res).ok);
    CHECK(res.added.size() == 2);
    CHECK(res.skipped.empty());
    Session x;
    REQUIRE(newStore.Login("Mum", "mum password", x, err));
    LedgerData data;
    JsonIO::LoadReport rep;
    REQUIRE(SecureFile::LoadLedger(x, x.Dir() / "ledger.etpp", data, rep).ok);
    CHECK(data.expenses.size() == 2);
    CHECK(!newStore.Login("Mum", "dad password", x, err));
    CHECK(newStore.Login("Dad 2", "dad password", x, err));   // renamed because "Dad" was taken
    CHECK(newStore.Login("Dad", "new pc dad", x, err));

    // Adding the same family backup twice adds nothing new.
    Backup::FamilyResult again;
    REQUIRE(Backup::AddFamily(text, newStore, again).ok);
    CHECK(again.added.empty());
    CHECK(again.skipped.size() == 2);

    // A family file can't smuggle in other files.
    nlohmann::json j = nlohmann::json::parse(text);
    j["logins"][0]["files"]["..\\evil.exe"] = "TWFu";
    fs::path third = test::TempDir("family_third");
    AccountStore thirdStore(third / "accounts", kTestRounds);
    Backup::FamilyResult evil;
    REQUIRE(Backup::AddFamily(j.dump(), thirdStore, evil).ok);
    CHECK(evil.added.size() == 1);
    CHECK(evil.skipped.size() == 1);
    CHECK(!fs::exists(third / "evil.exe"));
    CHECK(!fs::exists(third / "accounts" / "evil.exe"));
}
