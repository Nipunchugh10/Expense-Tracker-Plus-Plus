#pragma once
#include <filesystem>
#include <string>
#include <vector>
#include "AtomicFile.h"

class AccountStore;
class Session;

// Encrypted personal backups (release 2.1), file extension .etppbackup.
//
// A backup is a small JSON envelope:
//   format     "etpp-backup", version 1
//   loginId    whose backup it is (shown before asking for the password)
//   createdAt  YYYY-MM-DD
//   account    the login's account.json (salts and locked keys only)
//   payload    the full backup (ledger, settings, category rules), encrypted with the login's
//              data key, base64
//
// So it opens only with that login's password or recovery key, on any PC, and it carries what is
// needed to recreate the login there. Nothing in it is readable without the password.
namespace Backup {

constexpr const char* kExtension = ".etppbackup";

struct Info {
    std::string loginId;
    std::string createdAt;
};

// Quick check on the first bytes of a file.
bool LooksLikeBackup(const std::string& head);
// Reads the envelope (no password needed). False if it isn't a valid encrypted backup.
bool ReadInfo(const std::string& text, Info& info);

IoResult Write(const AccountStore& store, const Session& session, const std::string& fullBackupJson,
               const std::string& createdAt, const std::filesystem::path& file);
// Decrypts with the backup's password or recovery key. Wrong secret, a changed byte or a mixed-up
// envelope all fail with a plain message, and `fullBackupJson` stays empty.
IoResult Open(const std::string& text, const std::string& passwordOrRecoveryKey, std::string& fullBackupJson);
// The account record inside the envelope (for recreating the login on a new PC, step 7).
std::string AccountRecord(const std::string& text);

// ── Family backup (.etppfamily): every login on this PC, copied still encrypted ──
// No password is needed to make or add it, because nothing in it is decrypted; each login keeps
// opening only with its own password or recovery key.
constexpr const char* kFamilyExtension = ".etppfamily";
bool LooksLikeFamily(const std::string& head);
IoResult WriteFamily(const AccountStore& store, const std::string& createdAt, const std::filesystem::path& file, int& count);
struct FamilyResult {
    std::vector<std::string> added;     // Login IDs as they are now on this PC
    std::vector<std::string> skipped;   // "Name: reason"
};
IoResult AddFamily(const std::string& text, AccountStore& store, FamilyResult& result);

} // namespace Backup
