#pragma once
#include <filesystem>
#include <string>
#include "AtomicFile.h"
#include "JsonIO.h"

class Session;
namespace Vault { class SecretKey; }
class ExpenseTracker;
struct LedgerData;

// Encrypted files of a logged-in person (release 2.1).
//
// File layout: "ETPPENC1" (8 bytes) | nonce (12) | AES-256-GCM ciphertext | tag (16).
// The authenticated context is the file's role plus the login's folder ID, so a file can't be
// swapped with another role's file or moved into another login and still open. Saving keeps
// the atomic write and the ".bak" copy (which is the previous encrypted version). Readable data
// only ever exists in memory and is wiped after use.
namespace SecureFile {

constexpr char kMagic[] = "ETPPENC1";
constexpr std::size_t kMagicSize = 8;

// File roles (part of the authenticated context).
constexpr const char* kLedgerRole = "ledger";
constexpr const char* kRulesRole = "rules";

// True when the bytes start with the encrypted-file marker.
bool LooksEncrypted(const std::string& fileBytes);

IoResult Write(const Session& session, const char* role, const std::filesystem::path& target, const std::string& plain,
               bool keepBackup = true);
// Fails with a plain message for: missing file, not encrypted, wrong login, or changed bytes.
// `plain` is empty unless it succeeds.
IoResult Read(const Session& session, const char* role, const std::filesystem::path& path, std::string& plain);

// The ledger (same JSON as expenses.json, inside the encryption).
IoResult SaveLedger(const Session& session, const ExpenseTracker& tracker, const std::filesystem::path& target);
IoResult LoadLedger(const Session& session, const std::filesystem::path& path, LedgerData& out, JsonIO::LoadReport& report);
// The same with a key and context passed in (for background jobs, which must not hold the session).
IoResult LoadLedgerWithKey(const Vault::SecretKey& key, const std::string& context, const std::filesystem::path& path,
                           LedgerData& out, JsonIO::LoadReport& report);

} // namespace SecureFile
