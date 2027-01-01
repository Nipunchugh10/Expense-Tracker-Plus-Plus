// Encrypted ledger files (release 2.1): round trip, tamper detection, wrong login, no plaintext on disk.
#include "TestFramework.h"
#include "TestHelpers.h"
#include "Accounts.h"
#include "ExpenseTracker.h"
#include "AutoCategorizer.h"
#include "Migration.h"
#include "SecureFile.h"
#include <fstream>

namespace fs = std::filesystem;

namespace {
constexpr unsigned kTestRounds = 1000;

void Fill(ExpenseTracker& t) {
    t.AddExpense(test::MakeExpense("Rent for flat 4B", 22000, Date{2026, 11, 1}, "Housing"));
    t.AddExpense(test::MakeExpense("Salary November", 85000, Date{2026, 11, 1}, "Salary", "INR", TransactionType::Income));
    t.AddExpense(test::MakeExpense("Domain renewal", 12.99, Date{2026, 11, 12}, "Software", "USD"));
}

bool FileContains(const fs::path& p, const std::string& needle) {
    return test::ReadText(p).find(needle) != std::string::npos;
}
} // namespace

TEST_CASE("An encrypted ledger saves and loads back exactly, with nothing readable on disk") {
    fs::path dir = test::TempDir("securefile_roundtrip");
    AccountStore store(dir / "accounts", kTestRounds);
    Session s;
    std::string rk, err;
    REQUIRE(store.Create("Nipun", "my secret pass", s, rk, err));

    ExpenseTracker t;
    Fill(t);
    const fs::path file = s.Dir() / "ledger.etpp";
    REQUIRE(SecureFile::SaveLedger(s, t, file).ok);

    const std::string bytes = test::ReadText(file);
    CHECK(SecureFile::LooksEncrypted(bytes));
    for (const char* secret : {"Rent for flat 4B", "Salary", "Housing", "22000.0", "85000.0", "description"}) {
        CHECK(bytes.find(secret) == std::string::npos);
    }

    LedgerData data;
    JsonIO::LoadReport rep;
    REQUIRE(SecureFile::LoadLedger(s, file, data, rep).ok);
    ExpenseTracker back;
    back.ReplaceAll(std::move(data));
    CHECK(back.GetExpenseCount() == 3);
    CHECK(back.GetTotal(2026, 11, TransactionType::Income).amount == t.GetTotal(2026, 11, TransactionType::Income).amount);
    CHECK(back.GetTotal(2026, 11, TransactionType::Expense).amount == t.GetTotal(2026, 11, TransactionType::Expense).amount);
    CHECK(JsonIO::Serialize(back) == JsonIO::Serialize(t));

    // Saving again keeps the previous version as .bak, and that copy is encrypted too.
    t.AddExpense(test::MakeExpense("Groceries", 1500, Date{2026, 11, 20}, "Groceries"));
    REQUIRE(SecureFile::SaveLedger(s, t, file).ok);
    REQUIRE(fs::exists(fs::path(file.string() + ".bak")));
    CHECK(SecureFile::LooksEncrypted(test::ReadText(fs::path(file.string() + ".bak"))));
    CHECK(!FileContains(fs::path(file.string() + ".bak"), "Rent"));
    LedgerData old;
    JsonIO::LoadReport oldRep;
    REQUIRE(SecureFile::LoadLedger(s, fs::path(file.string() + ".bak"), old, oldRep).ok);
    CHECK(old.expenses.size() == 3);
    CHECK(!fs::exists(fs::path(file.string() + ".tmp")));   // no leftover temp file
}

TEST_CASE("A changed, cut or foreign encrypted file is refused, never half-read") {
    fs::path dir = test::TempDir("securefile_tamper");
    AccountStore store(dir / "accounts", kTestRounds);
    Session mum, dad;
    std::string rk, err;
    REQUIRE(store.Create("Mum", "mum password", mum, rk, err));
    REQUIRE(store.Create("Dad", "dad password", dad, rk, err));

    ExpenseTracker t;
    Fill(t);
    const fs::path file = mum.Dir() / "ledger.etpp";
    REQUIRE(SecureFile::SaveLedger(mum, t, file).ok);
    const std::string good = test::ReadText(file);

    LedgerData data;
    JsonIO::LoadReport rep;
    // One changed byte anywhere after the marker.
    for (std::size_t pos : {SecureFile::kMagicSize, good.size() / 2, good.size() - 1}) {
        std::string bad = good;
        bad[pos] = static_cast<char>(bad[pos] ^ 0x20);
        test::WriteText(file, bad);
        CHECK(!SecureFile::LoadLedger(mum, file, data, rep).ok);
        CHECK(data.expenses.empty());
    }
    // Cut short.
    test::WriteText(file, good.substr(0, good.size() - 10));
    CHECK(!SecureFile::LoadLedger(mum, file, data, rep).ok);
    // Copied into Dad's folder: Dad can't open it, and neither can Mum's key under Dad's context.
    test::WriteText(dad.Dir() / "ledger.etpp", good);
    CHECK(!SecureFile::LoadLedger(dad, dad.Dir() / "ledger.etpp", data, rep).ok);
    // A rules file can't be passed off as the ledger.
    test::WriteText(file, good);
    std::string plain;
    CHECK(!SecureFile::Read(mum, SecureFile::kRulesRole, file, plain).ok);
    CHECK(plain.empty());
    // A plain (unencrypted) JSON ledger is not accepted here.
    test::WriteText(file, JsonIO::Serialize(t));
    CHECK(!SecureFile::LoadLedger(mum, file, data, rep).ok);
    // The original still opens.
    test::WriteText(file, good);
    CHECK(SecureFile::LoadLedger(mum, file, data, rep).ok);
}

TEST_CASE("Nothing is saved or opened without a logged-in session") {
    fs::path dir = test::TempDir("securefile_closed");
    AccountStore store(dir / "accounts", kTestRounds);
    Session s;
    std::string rk, err;
    REQUIRE(store.Create("Solo", "solo password", s, rk, err));
    ExpenseTracker t;
    Fill(t);
    const fs::path file = s.Dir() / "ledger.etpp";
    REQUIRE(SecureFile::SaveLedger(s, t, file).ok);
    const fs::path folder = s.Dir();
    s.Close();   // Lock / app closed

    CHECK(!SecureFile::SaveLedger(s, t, folder / "other.etpp").ok);
    CHECK(!fs::exists(folder / "other.etpp"));
    LedgerData data;
    JsonIO::LoadReport rep;
    CHECK(!SecureFile::LoadLedger(s, file, data, rep).ok);

    Session again;
    REQUIRE(store.Login("Solo", "solo password", again, err));
    CHECK(SecureFile::LoadLedger(again, file, data, rep).ok);
}

TEST_CASE("Moving old data into a login removes only the app's own unprotected files") {
    fs::path dir = test::TempDir("migration_files");
    ExpenseTracker t;
    Fill(t);
    const std::string plain = JsonIO::Serialize(t);
    // The app's own unprotected files...
    for (const char* name : {"expenses.json", "expenses.json.bak", "expenses.json.tmp", "expenses.v1.bak.json",
                             "expenses.before-reset-20261101-101010.json", "expenses.before-restore-20261102-111111.json",
                             "expenses.corrupt-20261103-121212.json", "category_rules.json", "category_rules.json.bak"}) {
        test::WriteText(dir / name, plain);
    }
    // ...and things that must never be touched.
    test::WriteText(dir / "settings.json", "{\"theme\":\"DarkModern\"}");
    test::WriteText(dir / "my notes.json", "keep me");
    test::WriteText(dir / "expenses.csv", "keep me too");
    test::WriteText(dir / "report-2026-11.html", "keep");
    fs::create_directories(dir / "accounts" / "abc");
    test::WriteText(dir / "accounts" / "abc" / "expenses.json", "inside a subfolder: keep");

    auto found = Migration::PlainDataFiles(dir);
    CHECK(found.size() == 9);
    auto left = Migration::RemovePlainData(dir);
    CHECK(left.empty());
    CHECK(!fs::exists(dir / "expenses.json"));
    CHECK(!fs::exists(dir / "expenses.v1.bak.json"));
    CHECK(!fs::exists(dir / "category_rules.json.bak"));
    CHECK(fs::exists(dir / "settings.json"));
    CHECK(fs::exists(dir / "my notes.json"));
    CHECK(fs::exists(dir / "expenses.csv"));
    CHECK(fs::exists(dir / "report-2026-11.html"));
    CHECK(fs::exists(dir / "accounts" / "abc" / "expenses.json"));
    CHECK(Migration::PlainDataFiles(dir).empty());
}

TEST_CASE("The whole move: old ledger in, encrypted copy checked, nothing readable left") {
    fs::path dir = test::TempDir("migration_full");
    ExpenseTracker t;
    Fill(t);
    REQUIRE(JsonIO::Save(t, dir / "expenses.json").ok);
    AutoCategorizer rules;
    rules.ResetToDefaults();
    REQUIRE(rules.Save(dir / "category_rules.json").ok);

    // What App::ProtectExistingData does, step by step.
    LedgerData plain;
    JsonIO::LoadReport rep;
    REQUIRE(JsonIO::Load(dir / "expenses.json", plain, rep).ok);
    AccountStore store(dir / "accounts", kTestRounds);
    Session s;
    std::string rk, err;
    REQUIRE(store.Create("Upgrader", "upgrade password", s, rk, err));
    ExpenseTracker moved;
    moved.ReplaceAll(std::move(plain));
    REQUIRE(SecureFile::SaveLedger(s, moved, s.Dir() / "ledger.etpp").ok);
    AutoCategorizer loadedRules;
    REQUIRE(loadedRules.Load(dir / "category_rules.json").ok);
    REQUIRE(SecureFile::Write(s, SecureFile::kRulesRole, s.Dir() / "rules.etpp", loadedRules.Serialize()).ok);

    LedgerData check;
    JsonIO::LoadReport checkRep;
    REQUIRE(SecureFile::LoadLedger(s, s.Dir() / "ledger.etpp", check, checkRep).ok);
    ExpenseTracker copy;
    copy.ReplaceAll(std::move(check));
    REQUIRE(JsonIO::Serialize(copy) == JsonIO::Serialize(t));
    CHECK(Migration::RemovePlainData(dir).empty());

    // No readable transaction text anywhere under the data folder.
    for (auto& entry : fs::recursive_directory_iterator(dir)) {
        if (!entry.is_regular_file()) continue;
        std::string text = test::ReadText(entry.path());
        CHECK(text.find("Rent for flat 4B") == std::string::npos);
        CHECK(text.find("Salary November") == std::string::npos);
    }
    // Next login: everything opens, rules included.
    s.Close();
    Session again;
    REQUIRE(store.Login("Upgrader", "upgrade password", again, err));
    std::string rulesText;
    REQUIRE(SecureFile::Read(again, SecureFile::kRulesRole, again.Dir() / "rules.etpp", rulesText).ok);
    AutoCategorizer back;
    REQUIRE(back.Deserialize(rulesText).ok);
    CHECK(back.Serialize() == loadedRules.Serialize());
}
