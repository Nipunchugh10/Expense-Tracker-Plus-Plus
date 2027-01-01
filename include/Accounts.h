#pragma once
#include <filesystem>
#include <map>
#include <string>
#include <vector>
#include "Vault.h"

// Logins (release 2.1). Several people can use the app on one PC; each login has its own
// folder, its own data key and its own recovery key:
//
//   <data folder>\accounts\<folder id>\account.json   login ID + the data key, locked twice
//                                                    (by the password, by the recovery key)
//
// Nothing in account.json is secret on its own: the password and the recovery key are never
// stored, and the data key is only stored encrypted.

// A logged-in person. Holds the data key in memory until Close() (Lock / app exit).
class Session {
public:
    bool IsOpen() const { return !dataKey.Empty(); }
    const std::string& LoginId() const { return loginId; }
    const std::string& FolderId() const { return folderId; }
    const std::filesystem::path& Dir() const { return dir; }
    const Vault::SecretKey& DataKey() const { return dataKey; }
    // Authenticated context for one of this person's files: a file can't be moved into
    // another login's folder (or renamed) and still open.
    std::string Context(const std::string& fileRole) const;
    static std::string MakeContext(const std::string& fileRole, const std::string& folderId);
    void Close();   // wipes the data key

private:
    friend class AccountStore;
    std::string loginId;
    std::string folderId;
    std::filesystem::path dir;
    Vault::SecretKey dataKey;
};

struct AccountSummary {
    std::string loginId;
    std::string folderId;
};

class AccountStore {
public:
    // `accountsDir` is <data folder>\accounts (created when the first login is made).
    // `rounds` is only lowered by the tests (PBKDF2 at 600,000 rounds takes ~0.2 s).
    explicit AccountStore(std::filesystem::path accountsDir, unsigned rounds = Vault::kPasswordRounds);

    static constexpr std::size_t kMinIdLength = 3;
    static constexpr std::size_t kMaxIdLength = 32;
    static constexpr std::size_t kMaxPasswordBytes = 1024;
    // Same message for an unknown ID and a wrong password, so the login screen never reveals
    // which IDs exist.
    static constexpr const char* kWrongLogin = "Login ID or password is wrong.";

    // Trims and checks a login ID (3-32 characters, no control characters).
    static bool ValidateLoginId(const std::string& typed, std::string& normalized, std::string& error);
    // At least 8 characters (anything allowed), at most 1024 bytes.
    static bool ValidatePassword(const std::string& password, std::string& error);
    // 0 = too short, 1 = weak, 2 = okay, 3 = strong (length and variety of characters).
    static int PasswordStrength(const std::string& password);

    bool HasAnyAccount() const;
    std::vector<AccountSummary> List() const;    // unreadable folders are skipped
    bool IdTaken(const std::string& loginId) const;   // not case-sensitive

    // Creates a login and logs it in. `recoveryKey` is filled with the key to show once.
    bool Create(const std::string& loginId, const std::string& password, Session& out,
                std::string& recoveryKey, std::string& error);
    bool Login(const std::string& loginId, const std::string& password, Session& out, std::string& error);
    // Forgot password: the recovery key opens the login, then a new password is set.
    bool ResetPassword(const std::string& loginId, const std::string& recoveryKey, const std::string& newPassword,
                       Session& out, std::string& error);

    // Re-checks the password of an open session (before exports and other sensitive actions).
    bool VerifyPassword(const Session& session, const std::string& password) const;
    bool ChangePassword(const Session& session, const std::string& currentPassword, const std::string& newPassword,
                        std::string& error);
    // Replaces the recovery key (the old one stops working). Needs the current password.
    bool ReplaceRecoveryKey(const Session& session, const std::string& password, std::string& recoveryKey,
                            std::string& error);
    // Deletes this login's folder (all of its data). Needs the current password.
    bool Delete(Session& session, const std::string& password, std::string& error);

    // The login's account.json as text (salts and locked keys only, nothing readable). Put inside
    // backups so a backup can be opened, and the login recreated, on another PC.
    std::string RecordText(const Session& session) const;
    // Opens a record (from a backup) with its password, or with its recovery key.
    // Fills the data key, login ID and folder ID. False when neither works.
    static bool OpenRecordText(const std::string& recordJson, const std::string& passwordOrRecoveryKey,
                               Vault::SecretKey& dataKey, std::string& loginId, std::string& folderId);

    // Moving to a new PC: recreates a login from the record inside a backup, with the same folder
    // ID, password and recovery key. `secret` (password or recovery key) must open it.
    // `newLoginId` (may be empty) replaces the Login ID when it is already used on this PC; then
    // `idTaken` is set and nothing is created.
    bool ImportLogin(const std::string& recordJson, const std::string& secret, const std::string& newLoginId,
                     Session& out, std::string& error, bool& idTaken);
    // Family backup: adds a login copied as it is (still encrypted, nothing is opened, no password
    // needed). `files` holds ledger.etpp / rules.etpp. A Login ID already used here gets " 2", " 3"...
    // False (with `reason`) when that login is already on this PC or the record is invalid.
    bool AddCopiedLogin(const std::string& recordJson, const std::map<std::string, std::string>& files,
                        std::string& loginId, std::string& reason);
    const std::filesystem::path& Root() const { return root; }

private:
    struct Record;
    bool ReadRecord(const std::filesystem::path& file, Record& r) const;
    // `expectedFolderId` empty = don't check which folder the record came from (backups).
    static bool ParseRecord(const std::string& text, Record& r, const std::string& expectedFolderId);
    static bool WriteRecord(const std::filesystem::path& dir, const Record& r, std::string& error);
    bool FindRecord(const std::string& loginId, Record& r, std::filesystem::path& dir) const;
    static bool OpenWithPassword(const Record& r, const std::string& password, Vault::SecretKey& dataKey);

    std::filesystem::path root;
    unsigned rounds;
};
