#include "Backup.h"
#include "Accounts.h"
#include "Vault.h"
#include <map>
#include <nlohmann/json.hpp>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace Backup {

namespace {
constexpr const char* kFormat = "etpp-backup";
constexpr int kVersion = 1;
constexpr const char* kRole = "backup";

bool ParseEnvelope(const std::string& text, json& j) {
    j = json::parse(text, nullptr, false);
    if (!j.is_object()) return false;
    auto f = j.find("format");
    auto v = j.find("version");
    return f != j.end() && f->is_string() && f->get<std::string>() == kFormat && v != j.end() &&
           v->is_number_integer() && v->get<long long>() == kVersion && j.contains("account") && j["account"].is_string() &&
           j.contains("payload") && j["payload"].is_string() && j.contains("loginId") && j["loginId"].is_string();
}
} // namespace

bool LooksLikeBackup(const std::string& head) {
    return head.find("\"etpp-backup\"") != std::string::npos;
}

bool ReadInfo(const std::string& text, Info& info) {
    json j;
    if (!ParseEnvelope(text, j)) return false;
    info.loginId = j["loginId"].get<std::string>();
    info.createdAt = j.contains("createdAt") && j["createdAt"].is_string() ? j["createdAt"].get<std::string>() : std::string();
    return true;
}

std::string AccountRecord(const std::string& text) {
    json j;
    return ParseEnvelope(text, j) ? j["account"].get<std::string>() : std::string();
}

IoResult Write(const AccountStore& store, const Session& session, const std::string& fullBackupJson,
               const std::string& createdAt, const fs::path& file) {
    if (!session.IsOpen()) return IoResult::Fail("Not logged in.");
    const std::string record = store.RecordText(session);
    if (record.empty()) return IoResult::Fail("Could not read this login's settings.");
    Vault::Bytes sealed;
    if (!Vault::Seal(session.DataKey(), fullBackupJson, session.Context(kRole), sealed)) {
        return IoResult::Fail("Windows could not encrypt the backup.");
    }
    json j = {
        {"format", kFormat},
        {"version", kVersion},
        {"loginId", session.LoginId()},
        {"createdAt", createdAt},
        {"account", record},
        {"payload", Vault::ToBase64(sealed)},
    };
    AtomicWriteOptions opts;
    opts.keepBackup = false;
    return WriteFileAtomic(file, j.dump(1), opts);
}

IoResult Open(const std::string& text, const std::string& secret, std::string& fullBackupJson) {
    Vault::Wipe(fullBackupJson);
    json j;
    if (!ParseEnvelope(text, j)) return IoResult::Fail("This is not an Expense Tracker Plus Plus backup, or it is damaged.");
    Vault::SecretKey dataKey;
    std::string loginId, folderId;
    if (!AccountStore::OpenRecordText(j["account"].get<std::string>(), secret, dataKey, loginId, folderId)) {
        return IoResult::Fail("The password or recovery key is wrong for this backup.");
    }
    Vault::Bytes sealed;
    if (!Vault::FromBase64(j["payload"].get<std::string>(), sealed) ||
        !Vault::Open(dataKey, sealed, Session::MakeContext(kRole, folderId), fullBackupJson)) {
        return IoResult::Fail("The backup could not be opened: it was changed or damaged.");
    }
    return IoResult::Ok();
}

// ── Family backup ─────────────────────────────────────────────────

namespace {
constexpr const char* kFamilyFormat = "etpp-family";
const char* const kFamilyFiles[] = {"ledger.etpp", "rules.etpp"};
} // namespace

bool LooksLikeFamily(const std::string& head) {
    return head.find("\"etpp-family\"") != std::string::npos;
}

IoResult WriteFamily(const AccountStore& store, const std::string& createdAt, const fs::path& file, int& count) {
    count = 0;
    json logins = json::array();
    for (const AccountSummary& a : store.List()) {
        const fs::path dir = store.Root() / a.folderId;
        std::string record;
        if (!ReadWholeFile(dir / "account.json", record).ok) continue;
        json entry = {{"loginId", a.loginId}, {"account", record}, {"files", json::object()}};
        std::error_code ec;
        for (const char* name : kFamilyFiles) {
            if (!fs::exists(dir / name, ec)) continue;
            std::string bytes;
            if (!ReadWholeFile(dir / name, bytes).ok) return IoResult::Fail("Could not read the data of \"" + a.loginId + "\".");
            entry["files"][name] = Vault::ToBase64(Vault::Bytes(bytes.begin(), bytes.end()));
        }
        logins.push_back(entry);
        count++;
    }
    if (count == 0) return IoResult::Fail("There are no logins to back up.");
    json j = {{"format", kFamilyFormat}, {"version", 1}, {"createdAt", createdAt}, {"logins", logins}};
    AtomicWriteOptions opts;
    opts.keepBackup = false;
    return WriteFileAtomic(file, j.dump(1), opts);
}

IoResult AddFamily(const std::string& text, AccountStore& store, FamilyResult& result) {
    json j = json::parse(text, nullptr, false);
    if (!j.is_object() || !j.contains("format") || !j["format"].is_string() || j["format"].get<std::string>() != kFamilyFormat ||
        !j.contains("version") || !j["version"].is_number_integer() || j["version"].get<long long>() != 1 ||
        !j.contains("logins") || !j["logins"].is_array()) {
        return IoResult::Fail("This is not an Expense Tracker Plus Plus family backup, or it is damaged.");
    }
    for (auto& entry : j["logins"]) {
        std::string name = entry.is_object() && entry.contains("loginId") && entry["loginId"].is_string()
                               ? entry["loginId"].get<std::string>() : std::string("(unnamed)");
        if (!entry.is_object() || !entry.contains("account") || !entry["account"].is_string() || !entry.contains("files") ||
            !entry["files"].is_object()) {
            result.skipped.push_back(name + ": damaged");
            continue;
        }
        std::map<std::string, std::string> files;
        bool ok = true;
        for (auto& [fileName, b64] : entry["files"].items()) {
            Vault::Bytes bytes;
            if (!b64.is_string() || !Vault::FromBase64(b64.get<std::string>(), bytes)) {
                ok = false;
                break;
            }
            files[fileName] = std::string(bytes.begin(), bytes.end());
        }
        std::string loginId, reason;
        if (!ok) {
            result.skipped.push_back(name + ": damaged");
        } else if (store.AddCopiedLogin(entry["account"].get<std::string>(), files, loginId, reason)) {
            result.added.push_back(loginId);
        } else {
            result.skipped.push_back(name + ": " + reason);
        }
    }
    return IoResult::Ok();
}

} // namespace Backup
