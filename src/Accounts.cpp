#include "Accounts.h"
#include "AtomicFile.h"
#include "Utils.h"
#include "Validation.h"
#include <nlohmann/json.hpp>
#include <algorithm>

namespace fs = std::filesystem;
using json = nlohmann::json;

namespace {

constexpr const char* kAccountFile = "account.json";
constexpr const char* kFormat = "etpp-account";
constexpr int kFormatVersion = 1;
// Bounds for the stored PBKDF2 round count: a hostile account.json must not be able to
// freeze the app (huge count) or weaken a login (tiny count).
constexpr unsigned long long kMinRounds = 1000;
constexpr unsigned long long kMaxRounds = 10000000;
constexpr std::size_t kWrappedSize = Vault::kNonceSize + Vault::kKeySize + Vault::kTagSize;

std::string NewFolderId() {
    unsigned char raw[16];
    if (!Vault::RandomBytes(raw, sizeof(raw))) return std::string();
    static const char hex[] = "0123456789abcdef";
    std::string id;
    for (unsigned char b : raw) {
        id += hex[b >> 4];
        id += hex[b & 15];
    }
    return id;
}

bool IsFolderId(const std::string& s) {
    return s.size() == 32 && std::all_of(s.begin(), s.end(), [](char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'); });
}

bool SameKey(const Vault::SecretKey& a, const Vault::SecretKey& b) {
    if (a.Empty() || b.Empty()) return false;
    unsigned char diff = 0;
    for (std::size_t i = 0; i < Vault::kKeySize; i++) diff |= static_cast<unsigned char>(a.Data()[i] ^ b.Data()[i]);
    return diff == 0;
}

bool NewSalt(Vault::Bytes& salt) {
    salt.assign(Vault::kSaltSize, 0);
    return Vault::RandomBytes(salt.data(), salt.size());
}

} // namespace

// ── Session ───────────────────────────────────────────────────────

std::string Session::Context(const std::string& fileRole) const {
    return MakeContext(fileRole, folderId);
}

std::string Session::MakeContext(const std::string& fileRole, const std::string& folderId) {
    return "ETPP " + fileRole + " v1|" + folderId;
}

void Session::Close() {
    dataKey.Wipe();
    loginId.clear();
    folderId.clear();
    dir.clear();
}

// ── Records ───────────────────────────────────────────────────────

struct AccountStore::Record {
    std::string folderId;
    std::string loginId;
    std::string created;
    unsigned long long rounds = Vault::kPasswordRounds;
    Vault::Bytes passwordSalt;
    Vault::Bytes keyByPassword;
    Vault::Bytes recoverySalt;
    Vault::Bytes keyByRecovery;
};

AccountStore::AccountStore(fs::path accountsDir, unsigned r) : root(std::move(accountsDir)), rounds(r) {}

bool AccountStore::ReadRecord(const fs::path& file, Record& r) const {
    std::string text;
    if (!ReadWholeFile(file, text).ok) return false;
    return ParseRecord(text, r, file.parent_path().filename().string());
}

bool AccountStore::ParseRecord(const std::string& text, Record& r, const std::string& expectedFolderId) {
    if (text.size() > 64 * 1024) return false;
    json j = json::parse(text, nullptr, false);
    if (!j.is_object()) return false;
    auto str = [&](const char* key, std::string& out) {
        auto it = j.find(key);
        if (it == j.end() || !it->is_string()) return false;
        out = it->get<std::string>();
        return true;
    };
    auto bytes = [&](const char* key, Vault::Bytes& out) {
        std::string b64;
        return str(key, b64) && b64.size() <= 256 && Vault::FromBase64(b64, out);
    };
    std::string format;
    if (!str("format", format) || format != kFormat) return false;
    if (!j.contains("version") || !j["version"].is_number_integer() || j["version"].get<long long>() != kFormatVersion) return false;
    if (!j.contains("rounds") || !j["rounds"].is_number_unsigned()) return false;
    r.rounds = j["rounds"].get<unsigned long long>();
    if (r.rounds < kMinRounds || r.rounds > kMaxRounds) return false;
    std::string id;
    if (!str("folderId", r.folderId) || !IsFolderId(r.folderId)) return false;
    if (!expectedFolderId.empty() && r.folderId != expectedFolderId) return false;
    std::string idError;
    if (!str("loginId", id) || !ValidateLoginId(id, r.loginId, idError)) return false;
    str("created", r.created);
    return bytes("passwordSalt", r.passwordSalt) && r.passwordSalt.size() == Vault::kSaltSize &&
           bytes("keyByPassword", r.keyByPassword) && r.keyByPassword.size() == kWrappedSize &&
           bytes("recoverySalt", r.recoverySalt) && r.recoverySalt.size() == Vault::kSaltSize &&
           bytes("keyByRecovery", r.keyByRecovery) && r.keyByRecovery.size() == kWrappedSize;
}

bool AccountStore::WriteRecord(const fs::path& dir, const Record& r, std::string& error) {
    json j = {
        {"format", kFormat},
        {"version", kFormatVersion},
        {"folderId", r.folderId},
        {"loginId", r.loginId},
        {"created", r.created},
        {"kdf", "pbkdf2-sha256"},
        {"rounds", r.rounds},
        {"passwordSalt", Vault::ToBase64(r.passwordSalt)},
        {"keyByPassword", Vault::ToBase64(r.keyByPassword)},
        {"recoverySalt", Vault::ToBase64(r.recoverySalt)},
        {"keyByRecovery", Vault::ToBase64(r.keyByRecovery)},
    };
    // No .bak: a backup copy would let an old (maybe leaked) password keep working.
    AtomicWriteOptions opts;
    opts.keepBackup = false;
    IoResult res = WriteFileAtomic(dir / kAccountFile, j.dump(2), opts);
    if (!res.ok) error = res.message;
    return res.ok;
}

bool AccountStore::FindRecord(const std::string& loginId, Record& r, fs::path& dir) const {
    std::string wanted, ignore;
    if (!ValidateLoginId(loginId, wanted, ignore)) return false;
    wanted = Utils::ToLower(wanted);
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        Record candidate;
        if (ReadRecord(it->path() / kAccountFile, candidate) && Utils::ToLower(candidate.loginId) == wanted) {
            r = candidate;
            dir = it->path();
            return true;
        }
    }
    return false;
}

bool AccountStore::OpenWithPassword(const Record& r, const std::string& password, Vault::SecretKey& dataKey) {
    Vault::SecretKey lock;
    return Vault::KeyFromPassword(password, r.passwordSalt, r.rounds, lock) && Vault::UnwrapKey(lock, r.keyByPassword, dataKey);
}

// ── Rules ─────────────────────────────────────────────────────────

bool AccountStore::ValidateLoginId(const std::string& typed, std::string& normalized, std::string& error) {
    normalized = Validation::NormalizeText(typed, 256);
    const std::size_t n = Vault::PasswordLength(normalized);   // characters, not bytes
    if (n < kMinIdLength) {
        error = "The Login ID needs at least 3 characters.";
        return false;
    }
    if (n > kMaxIdLength) {
        error = "The Login ID can have at most 32 characters.";
        return false;
    }
    return true;
}

bool AccountStore::ValidatePassword(const std::string& password, std::string& error) {
    if (Vault::PasswordLength(password) < Vault::kMinPasswordLength) {
        error = "The password needs at least 8 characters.";
        return false;
    }
    if (password.size() > kMaxPasswordBytes) {
        error = "That password is too long.";
        return false;
    }
    return true;
}

int AccountStore::PasswordStrength(const std::string& password) {
    const std::size_t n = Vault::PasswordLength(password);
    if (n < Vault::kMinPasswordLength) return 0;
    bool lower = false, upper = false, digit = false, other = false;
    for (unsigned char c : password) {
        if (c >= 'a' && c <= 'z') lower = true;
        else if (c >= 'A' && c <= 'Z') upper = true;
        else if (c >= '0' && c <= '9') digit = true;
        else other = true;   // symbols, spaces and non-English letters
    }
    const int kinds = lower + upper + digit + other;
    if (n >= 14 || (n >= 12 && kinds >= 3)) return 3;
    if (n >= 10 || kinds >= 3) return 2;
    return 1;
}

// ── Listing ───────────────────────────────────────────────────────

std::vector<AccountSummary> AccountStore::List() const {
    std::vector<AccountSummary> out;
    std::error_code ec;
    for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_directory(ec)) continue;
        Record r;
        if (ReadRecord(it->path() / kAccountFile, r)) out.push_back({r.loginId, r.folderId});
    }
    std::sort(out.begin(), out.end(), [](const AccountSummary& a, const AccountSummary& b) {
        return Utils::ToLower(a.loginId) < Utils::ToLower(b.loginId);
    });
    return out;
}

bool AccountStore::HasAnyAccount() const {
    return !List().empty();
}

bool AccountStore::IdTaken(const std::string& loginId) const {
    Record r;
    fs::path dir;
    return FindRecord(loginId, r, dir);
}

// ── Create / log in ───────────────────────────────────────────────

bool AccountStore::Create(const std::string& loginIdTyped, const std::string& password, Session& out,
                          std::string& recoveryKey, std::string& error) {
    out.Close();
    Vault::Wipe(recoveryKey);
    Record r;
    if (!ValidateLoginId(loginIdTyped, r.loginId, error) || !ValidatePassword(password, error)) return false;
    if (IdTaken(r.loginId)) {
        error = "This Login ID is already used on this PC. Choose another one.";
        return false;
    }
    r.folderId = NewFolderId();
    r.rounds = rounds;
    r.created = Date::Today().ToString();

    Vault::SecretKey dataKey, passwordLock, recoveryLock;
    std::string shown = Vault::NewRecoveryKey(), normalized;
    if (r.folderId.empty() || shown.empty() || !Vault::NormalizeRecoveryKey(shown, normalized) || !Vault::NewDataKey(dataKey) ||
        !NewSalt(r.passwordSalt) || !NewSalt(r.recoverySalt) ||
        !Vault::KeyFromPassword(password, r.passwordSalt, r.rounds, passwordLock) ||
        !Vault::WrapKey(passwordLock, dataKey, r.keyByPassword) ||
        !Vault::KeyFromRecoveryKey(normalized, r.recoverySalt, recoveryLock) ||
        !Vault::WrapKey(recoveryLock, dataKey, r.keyByRecovery)) {
        Vault::Wipe(shown);
        Vault::Wipe(normalized);
        error = "Windows could not create the encryption keys. Please try again.";
        return false;
    }
    Vault::Wipe(normalized);

    const fs::path dir = root / r.folderId;
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec || !WriteRecord(dir, r, error)) {
        if (error.empty()) error = "Could not create the login folder: " + ec.message();
        fs::remove_all(dir, ec);
        Vault::Wipe(shown);
        return false;
    }
    out.loginId = r.loginId;
    out.folderId = r.folderId;
    out.dir = dir;
    out.dataKey = std::move(dataKey);
    recoveryKey = std::move(shown);
    return true;
}

bool AccountStore::Login(const std::string& loginId, const std::string& password, Session& out, std::string& error) {
    out.Close();
    Record r;
    fs::path dir;
    Vault::SecretKey dataKey;
    if (!FindRecord(loginId, r, dir)) {
        // Spend the same time as a real attempt, so timing doesn't reveal unknown IDs.
        Vault::Bytes salt(Vault::kSaltSize, 0);
        Vault::SecretKey ignore;
        Vault::KeyFromPassword(password, salt, rounds, ignore);
        error = kWrongLogin;
        return false;
    }
    if (!OpenWithPassword(r, password, dataKey)) {
        error = kWrongLogin;
        return false;
    }
    // Logins made with fewer rounds (older settings) are upgraded to the current count.
    if (r.rounds < rounds) {
        Record up = r;
        Vault::SecretKey lock;
        up.rounds = rounds;
        if (NewSalt(up.passwordSalt) && Vault::KeyFromPassword(password, up.passwordSalt, up.rounds, lock) &&
            Vault::WrapKey(lock, dataKey, up.keyByPassword)) {
            std::string ignore;
            WriteRecord(dir, up, ignore);   // best effort: the old record still works if this fails
        }
    }
    out.loginId = r.loginId;
    out.folderId = r.folderId;
    out.dir = dir;
    out.dataKey = std::move(dataKey);
    return true;
}

bool AccountStore::ResetPassword(const std::string& loginId, const std::string& recoveryKey, const std::string& newPassword,
                                 Session& out, std::string& error) {
    out.Close();
    if (!ValidatePassword(newPassword, error)) return false;
    static const char* kWrongRecovery = "Login ID or recovery key is wrong.";
    Record r;
    fs::path dir;
    std::string normalized;
    Vault::SecretKey recoveryLock, dataKey;
    if (!FindRecord(loginId, r, dir) || !Vault::NormalizeRecoveryKey(recoveryKey, normalized) ||
        !Vault::KeyFromRecoveryKey(normalized, r.recoverySalt, recoveryLock) ||
        !Vault::UnwrapKey(recoveryLock, r.keyByRecovery, dataKey)) {
        Vault::Wipe(normalized);
        error = kWrongRecovery;
        return false;
    }
    Vault::Wipe(normalized);
    Vault::SecretKey passwordLock;
    r.rounds = rounds;
    if (!NewSalt(r.passwordSalt) || !Vault::KeyFromPassword(newPassword, r.passwordSalt, r.rounds, passwordLock) ||
        !Vault::WrapKey(passwordLock, dataKey, r.keyByPassword)) {
        error = "Windows could not create the encryption keys. Please try again.";
        return false;
    }
    if (!WriteRecord(dir, r, error)) return false;
    out.loginId = r.loginId;
    out.folderId = r.folderId;
    out.dir = dir;
    out.dataKey = std::move(dataKey);
    return true;
}

// ── Actions on an open session ────────────────────────────────────

bool AccountStore::VerifyPassword(const Session& session, const std::string& password) const {
    if (!session.IsOpen()) return false;
    Record r;
    Vault::SecretKey dataKey;
    return ReadRecord(session.Dir() / kAccountFile, r) && OpenWithPassword(r, password, dataKey) &&
           SameKey(dataKey, session.DataKey());
}

bool AccountStore::ChangePassword(const Session& session, const std::string& currentPassword, const std::string& newPassword,
                                  std::string& error) {
    if (!VerifyPassword(session, currentPassword)) {
        error = "The current password is wrong.";
        return false;
    }
    if (!ValidatePassword(newPassword, error)) return false;
    Record r;
    Vault::SecretKey lock;
    if (!ReadRecord(session.Dir() / kAccountFile, r)) {
        error = "Could not read this login's settings.";
        return false;
    }
    r.rounds = rounds;
    if (!NewSalt(r.passwordSalt) || !Vault::KeyFromPassword(newPassword, r.passwordSalt, r.rounds, lock) ||
        !Vault::WrapKey(lock, session.DataKey(), r.keyByPassword)) {
        error = "Windows could not create the encryption keys. Please try again.";
        return false;
    }
    return WriteRecord(session.Dir(), r, error);
}

bool AccountStore::ReplaceRecoveryKey(const Session& session, const std::string& password, std::string& recoveryKey,
                                      std::string& error) {
    Vault::Wipe(recoveryKey);
    if (!VerifyPassword(session, password)) {
        error = "The password is wrong.";
        return false;
    }
    Record r;
    if (!ReadRecord(session.Dir() / kAccountFile, r)) {
        error = "Could not read this login's settings.";
        return false;
    }
    std::string shown = Vault::NewRecoveryKey(), normalized;
    Vault::SecretKey lock;
    if (shown.empty() || !Vault::NormalizeRecoveryKey(shown, normalized) || !NewSalt(r.recoverySalt) ||
        !Vault::KeyFromRecoveryKey(normalized, r.recoverySalt, lock) || !Vault::WrapKey(lock, session.DataKey(), r.keyByRecovery)) {
        Vault::Wipe(shown);
        Vault::Wipe(normalized);
        error = "Windows could not create the encryption keys. Please try again.";
        return false;
    }
    Vault::Wipe(normalized);
    if (!WriteRecord(session.Dir(), r, error)) {
        Vault::Wipe(shown);
        return false;
    }
    recoveryKey = std::move(shown);
    return true;
}

std::string AccountStore::RecordText(const Session& session) const {
    Record r;
    std::string text;
    if (!session.IsOpen() || !ReadWholeFile(session.Dir() / kAccountFile, text).ok ||
        !ParseRecord(text, r, session.FolderId())) {
        return std::string();
    }
    return text;
}

bool AccountStore::OpenRecordText(const std::string& recordJson, const std::string& secret, Vault::SecretKey& dataKey,
                                  std::string& loginId, std::string& folderId) {
    dataKey.Wipe();
    Record r;
    if (!ParseRecord(recordJson, r, std::string())) return false;
    bool ok = OpenWithPassword(r, secret, dataKey);
    if (!ok) {
        std::string normalized;
        Vault::SecretKey lock;
        ok = Vault::NormalizeRecoveryKey(secret, normalized) && Vault::KeyFromRecoveryKey(normalized, r.recoverySalt, lock) &&
             Vault::UnwrapKey(lock, r.keyByRecovery, dataKey);
        Vault::Wipe(normalized);
    }
    if (ok) {
        loginId = r.loginId;
        folderId = r.folderId;
    }
    return ok;
}

bool AccountStore::ImportLogin(const std::string& recordJson, const std::string& secret, const std::string& newLoginId,
                               Session& out, std::string& error, bool& idTaken) {
    out.Close();
    idTaken = false;
    Record r;
    if (!ParseRecord(recordJson, r, std::string())) {
        error = "The backup's login details are damaged.";
        return false;
    }
    std::error_code ec;
    const fs::path dir = root / r.folderId;
    if (fs::exists(dir, ec)) {
        error = "This login is already on this PC. Log in, then use File > Restore from Backup.";
        return false;
    }
    Vault::SecretKey dataKey;
    std::string loginId, folderId;
    if (!OpenRecordText(recordJson, secret, dataKey, loginId, folderId)) {
        error = "The password or recovery key is wrong for this backup.";
        return false;
    }
    if (!newLoginId.empty()) {
        std::string id;
        if (!ValidateLoginId(newLoginId, id, error)) return false;
        r.loginId = id;
    }
    if (IdTaken(r.loginId)) {
        idTaken = true;
        error = "The Login ID \"" + r.loginId + "\" is already used on this PC. Choose another one for this backup.";
        return false;
    }
    fs::create_directories(dir, ec);
    if (ec || !WriteRecord(dir, r, error)) {
        if (error.empty()) error = "Could not create the login folder: " + ec.message();
        fs::remove_all(dir, ec);
        return false;
    }
    out.loginId = r.loginId;
    out.folderId = r.folderId;
    out.dir = dir;
    out.dataKey = std::move(dataKey);
    return true;
}

bool AccountStore::AddCopiedLogin(const std::string& recordJson, const std::map<std::string, std::string>& files,
                                  std::string& loginId, std::string& reason) {
    Record r;
    if (!ParseRecord(recordJson, r, std::string())) {
        reason = "damaged login details";
        return false;
    }
    std::error_code ec;
    const fs::path dir = root / r.folderId;
    if (fs::exists(dir, ec)) {
        reason = "already on this PC";
        return false;
    }
    for (auto& [name, bytes] : files) {
        if (name != "ledger.etpp" && name != "rules.etpp") {
            reason = "unexpected file \"" + name + "\"";
            return false;
        }
        (void)bytes;
    }
    // A Login ID already used here gets a number, e.g. "Asha 2".
    const std::string base = r.loginId;
    for (int n = 2; IdTaken(r.loginId) && n < 1000; n++) {
        std::string suffix = " " + std::to_string(n);
        std::string head = base;
        while (Vault::PasswordLength(head) + suffix.size() > kMaxIdLength && !head.empty()) head.pop_back();
        r.loginId = head + suffix;
    }
    if (IdTaken(r.loginId)) {
        reason = "no free Login ID";
        return false;
    }
    fs::create_directories(dir, ec);
    std::string error;
    if (ec || !WriteRecord(dir, r, error)) {
        reason = error.empty() ? ec.message() : error;
        fs::remove_all(dir, ec);
        return false;
    }
    AtomicWriteOptions opts;
    opts.keepBackup = false;
    for (auto& [name, bytes] : files) {
        IoResult w = WriteFileAtomic(dir / name, bytes, opts);
        if (!w.ok) {
            reason = w.message;
            fs::remove_all(dir, ec);
            return false;
        }
    }
    loginId = r.loginId;
    return true;
}

bool AccountStore::Delete(Session& session, const std::string& password, std::string& error) {
    if (!VerifyPassword(session, password)) {
        error = "The password is wrong.";
        return false;
    }
    // Only ever delete a real login folder directly inside the accounts folder.
    const fs::path dir = session.Dir();
    std::error_code ec;
    if (!IsFolderId(dir.filename().string()) || fs::weakly_canonical(dir.parent_path(), ec) != fs::weakly_canonical(root, ec)) {
        error = "This login's folder is not where it should be, so it was not deleted.";
        return false;
    }
    fs::remove_all(dir, ec);
    if (ec) {
        error = "Could not delete the login folder: " + ec.message();
        return false;
    }
    session.Close();
    return true;
}
