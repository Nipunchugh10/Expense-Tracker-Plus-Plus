#include "SecureFile.h"
#include "Accounts.h"
#include "ExpenseTracker.h"
#include "Vault.h"
#include <cstring>

namespace fs = std::filesystem;

namespace SecureFile {

bool LooksEncrypted(const std::string& fileBytes) {
    return fileBytes.size() >= kMagicSize && std::memcmp(fileBytes.data(), kMagic, kMagicSize) == 0;
}

IoResult Write(const Session& session, const char* role, const fs::path& target, const std::string& plain, bool keepBackup) {
    if (!session.IsOpen()) return IoResult::Fail("Not logged in, so nothing was saved.");
    Vault::Bytes sealed;
    if (!Vault::Seal(session.DataKey(), plain, session.Context(role), sealed)) {
        return IoResult::Fail("Windows could not encrypt the data, so nothing was saved.");
    }
    std::string bytes(kMagic, kMagicSize);
    bytes.append(reinterpret_cast<const char*>(sealed.data()), sealed.size());
    AtomicWriteOptions opts;
    opts.keepBackup = keepBackup;
    return WriteFileAtomic(target, bytes, opts);   // only ciphertext ever touches the disk
}

IoResult Read(const Session& session, const char* role, const fs::path& path, std::string& plain) {
    Vault::Wipe(plain);
    if (!session.IsOpen()) return IoResult::Fail("Not logged in.");
    std::string bytes;
    IoResult r = ReadWholeFile(path, bytes);
    if (!r.ok) return r;
    if (!LooksEncrypted(bytes)) return IoResult::Fail("This file is not an encrypted Expense Tracker Plus Plus file.");
    Vault::Bytes sealed(bytes.begin() + static_cast<std::ptrdiff_t>(kMagicSize), bytes.end());
    if (!Vault::Open(session.DataKey(), sealed, session.Context(role), plain)) {
        return IoResult::Fail("This file could not be opened: it was changed, damaged, or belongs to another login.");
    }
    return IoResult::Ok();
}

IoResult SaveLedger(const Session& session, const ExpenseTracker& tracker, const fs::path& target) {
    std::string json = JsonIO::Serialize(tracker);
    IoResult r = Write(session, kLedgerRole, target, json, true);
    Vault::Wipe(json);
    return r;
}

IoResult LoadLedger(const Session& session, const fs::path& path, LedgerData& out, JsonIO::LoadReport& report) {
    if (!session.IsOpen()) return IoResult::Fail("Not logged in.");
    return LoadLedgerWithKey(session.DataKey(), session.Context(kLedgerRole), path, out, report);
}

IoResult LoadLedgerWithKey(const Vault::SecretKey& key, const std::string& context, const fs::path& path, LedgerData& out,
                           JsonIO::LoadReport& report) {
    std::string bytes;
    IoResult r = ReadWholeFile(path, bytes);
    if (!r.ok) return r;
    if (!LooksEncrypted(bytes)) return IoResult::Fail("This file is not an encrypted Expense Tracker Plus Plus file.");
    Vault::Bytes sealed(bytes.begin() + static_cast<std::ptrdiff_t>(kMagicSize), bytes.end());
    std::string json;
    if (!Vault::Open(key, sealed, context, json)) {
        return IoResult::Fail("This file could not be opened: it was changed, damaged, or belongs to another login.");
    }
    std::string error;
    bool ok = JsonIO::Deserialize(json, out, report, error);
    Vault::Wipe(json);
    return ok ? IoResult::Ok() : IoResult::Fail(error);
}

} // namespace SecureFile
