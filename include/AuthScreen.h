#pragma once
#include <string>

// The login screens shown on the right half of the welcome screen (release 2.1):
// choose (new user / log in), create a login, protect existing data (first start after the
// update), log in, forgot password (recovery key) and "save your recovery key".
//
// This class only draws the forms and keeps what is typed; App does the work (AccountStore)
// and tells the screen what happened. Typed passwords are wiped with ClearSecrets().
class AuthScreen {
public:
    enum class Page { Choose, Create, Protect, Login, Forgot, Recovery, OpenBackup };
    enum class Request { None, Create, Login, Reset, SaveRecoveryFile, RecoveryDone, PickBackup, ImportBackup };

    void Show(Page page);
    Page Current() const { return page; }
    Request Render(float width, float height, bool anyAccounts);

    // What the person typed (read by App when a request comes back).
    std::string loginId;
    std::string password;
    std::string repeat;
    std::string recoveryInput;

    // Set by App.
    std::string error;
    std::string recoveryKey;           // shown once on the Recovery page
    bool hasOldCopy = false;           // Protect page: offer to delete the %APPDATA% copy
    bool deleteOldCopy = true;
    std::string protectNote;           // Protect page: what was found
    std::string backupLabel;           // OpenBackup page: "Backup of Nipun from 2026-12-01"
    bool needNewId = false;            // OpenBackup page: the backup's Login ID is used on this PC
    std::string newLoginId;

    void LoginFailed();                // slows down repeated wrong tries
    void LoginSucceeded();
    void ClearSecrets();               // wipes password, repeat and recovery input
    void ClearRecoveryKey();

private:
    Request RenderChoose(float colW, bool anyAccounts);
    Request RenderCreate(float colW, bool protect, bool anyAccounts);
    Request RenderLogin(float colW);
    Request RenderForgot(float colW);
    Request RenderRecovery(float colW);
    Request RenderOpenBackup(float colW);
    Page backPage = Page::Choose;   // where Cancel on the OpenBackup page goes
    bool Field(const char* label, const char* id, std::string& value, bool secret, const char* hint = "");
    void StrengthBar(float width);
    bool LinkButton(const char* label);

    Page page = Page::Choose;
    bool focusFirst = true;
    float fieldWidth = 300.0f;   // the column width, set each frame
    bool showPassword = false;
    bool recoverySaved = false;
    bool copied = false;
    int failedAttempts = 0;
    double lockedUntil = 0.0;
};
