#pragma once
#include <atomic>
#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <thread>
#include <string>
#include <vector>
#include "Accounts.h"
#include "AppContext.h"
#include "AuthScreen.h"
#include "Backup.h"
#include "AutoCategorizer.h"
#include "CsvIO.h"
#include "JsonIO.h"
#include "CommandManager.h"
#include "ExpenseTracker.h"
#include "RateSync.h"
#include "ReportGenerator.h"
#include "Settings.h"
#include "SubscriptionDetector.h"
#include "ThemeManager.h"
#include "Tabs/AnalyticsTab.h"
#include "Tabs/BudgetTab.h"
#include "Tabs/DashboardTab.h"
#include "Tabs/ExpensesTab.h"
#include "Tabs/GoalsTab.h"
#include "Tabs/SubscriptionsTab.h"
#include "WelcomeScreen.h"

struct GLFWwindow;

class App {
public:
    App();
    App(const App&) = delete;
    App& operator=(const App&) = delete;

    void Init(GLFWwindow* window);   // after the ImGui/ImPlot contexts exist
    void PreFrame();                 // before ImGui::NewFrame (style changes)
    void Render();                   // one frame of UI

    // Called when the window wants to close. True when it is safe to exit
    // (nothing to save, or saved). False with a reason when saving failed.
    bool SaveBeforeExit(std::string& error);

private:
    enum class ImportStage { None, AskYear, AskDuplicates };

    void SetStatus(StatusLevel level, const std::string& message, std::vector<std::string> details = {});
    void Queue(std::function<void()> fn) { pending.push_back(std::move(fn)); }
    void ApplyPending();
    bool MutationsAllowed();   // false (with a warning) in read-only / blocked mode

    void LoadLedger();
    bool SaveLedger(bool quiet);
    void SaveCategorizer();
    void LoadCategorizer();

    // Logins (release 2.1)
    bool IsUnlocked() const { return session.IsOpen(); }
    bool GateVisible() const { return !session.IsOpen() || auth.Current() == AuthScreen::Page::Recovery; }
    std::filesystem::path LedgerPath() const { return session.Dir() / "ledger.etpp"; }
    std::filesystem::path RulesPath() const { return session.Dir() / "rules.etpp"; }
    void RenderGate();
    void HandleAuthRequest(AuthScreen::Request request);
    void OnUnlocked();
    void ProtectExistingData();   // first start after updating: move the unencrypted data into a login
    void SaveRecoveryKeyFile(const std::string& key);
    void Lock();
    void WipeSessionData();       // forget everything of the logged-in person (Lock, before a new login)

    // Exports ask for the password again (release 2.1).
    enum class PendingExport { None, FullBackup, Family, Csv, Json, ReportHtml, ReportMd };
    void RequestExport(PendingExport what);
    void RunExport(PendingExport what);
    void RenderReauthModal();
    void RenderBackupPasswordModal();
    void OpenEncryptedBackup();
    void ExportFamilyBackup();
    void AddFamilyBackup(const std::string& text);
    void PickBackupAtLogin();      // "Open a backup" on the login screens (new PC)
    void ImportBackupAtLogin();

    // File > Account (release 2.1)
    enum class AccountDialog { None, ChangePassword, NewRecoveryKey, DeleteLogin };
    void OpenAccountDialog(AccountDialog which);
    void RenderAccountModal();
    void ClearAccountFields();
    void SaveSettings();
    void RequestExit();

    void RequestRecurringGeneration(bool userInitiated);
    void DoGenerate(bool skipBacklog, bool announce);
    void DoReset();
    void StartRateSync(bool userInitiated);
    void PollRateSync();
    void DoUndo();
    void DoRedo();
    void CheckDayRollover();

    void StartImport();
    void ContinueImport(int legacyYear);
    void ApplyParsedImport(CsvIO::ParseResult&& parsed);
    void StartRestore();
    void DoRestore(bool replace);
    void PollJobs();
    void CommitImport(bool skipDuplicates);
    void OfferSubscriptionDetection(bool userInitiated);
    void ExportCsv();
    void ExportJson();
    void ExportReport(ReportGenerator::Format format);
    void ExportFullBackup();
    void RenderWelcome();
    void FinishWelcome();

    void RenderMenuBar();
    void RenderStatusBar();
    void RenderModals();
    void RenderEraseModal();
    void RenderShortcutsModal();
    void RenderLoadFailedModal();
    void RenderImportModals();
    void RenderDetectedSubscriptionsModal();
    void RenderBackfillModal();
    void RenderRatesModal();
    void RenderRulesModal();
    void RenderReportModal();
    void RenderAboutModal();
    void RenderDetailsModal();
    void RenderRestoreModal();
    void RenderBusyModal();

    // Runs `work` on a worker thread (file reading/parsing) and calls `onDone`
    // on the UI thread when it finishes. A "Working..." dialog blocks input
    // meanwhile, so the ledger cannot change underneath the job. The worker
    // owns its state, so closing the app never waits for it.
    template <class R>
    void RunJob(const std::string& label, std::function<R()> work, std::function<void(R&)> onDone) {
        struct State {
            std::atomic<bool> done{false};
            R result;
        };
        auto state = std::make_shared<State>();
        try {
            std::thread([state, work]() {
                try {
                    state->result = work();
                } catch (...) {
                    // result stays default-constructed, which reports failure
                }
                state->done.store(true, std::memory_order_release);
            }).detach();
        } catch (const std::exception& e) {
            SetStatus(StatusLevel::Error, std::string("Could not start background work: ") + e.what());
            return;
        }
        jobs.push_back({label, std::chrono::steady_clock::now(), [state, onDone]() {
            if (!state->done.load(std::memory_order_acquire)) return false;
            onDone(state->result);
            return true;
        }});
    }
    void HandleShortcuts();

    ExpenseTracker   tracker;
    CommandManager   commands;
    AutoCategorizer  categorizer;
    Settings         settings;
    AppContext       ctx;
    GLFWwindow*      window = nullptr;

    DashboardTab     dashboardTab;
    ExpensesTab      expensesTab;
    SubscriptionsTab subscriptionsTab;
    BudgetTab        budgetTab;
    GoalsTab         goalsTab;
    AnalyticsTab     analyticsTab;
    int              requestedTab = -1;   // AppTab to select on the next frame, -1 = none

    std::vector<std::function<void()>> pending;   // applied after the frame's widgets (P0-E2)

    // Status bar
    std::string              statusMessage;
    StatusLevel              statusLevel = StatusLevel::Info;
    float                    statusTimer = 0.0f;
    std::vector<std::string> statusDetails;
    bool                     openDetails = false;

    // Persistence state
    float autoSaveTimer = 0.0f;
    float autoSaveInterval = 60.0f;
    bool  saveBlocked = false;         // corrupt file not yet resolved, or newer schema
    bool  readOnly = false;
    std::string saveBlockedReason;
    bool  loadFailed = false;
    std::string loadFailedMessage;
    bool  loadBackupOk = false;
    std::filesystem::path loadBackupPath;
    int   loadedVersion = 0;
    bool  versionBackupDone = false;

    // Day rollover
    Date  lastDay;
    float dayCheckTimer = 0.0f;
    float minuteCheckTimer = 0.0f;

    // Import wizard
    ImportStage importStage = ImportStage::None;
    bool        openImportPopup = false;
    std::string importContent;
    std::string importFileName;
    bool        importCp1252 = false;
    CsvIO::ParseOptions importOptions;
    int         importYear = 0;
    std::vector<Expense> importDrafts;
    std::vector<std::string> importReasons;
    int         importSkipped = 0;
    size_t      importDuplicates = 0;
    int         importAutoCategorized = 0;

    // Subscriptions found in past payments (after an import, or Tools > Find Subscriptions)
    bool        openDetectedPopup = false;
    std::vector<DetectedSubscription> detectedSubs;
    std::vector<char> detectedSelected;
    std::vector<std::string> detectedUnresolved;

    // Background jobs (see RunJob)
    struct Job {
        std::string label;
        std::chrono::steady_clock::time_point started;
        std::function<bool()> poll;   // true once finished (and handled)
    };
    std::vector<Job> jobs;

    // Restore from backup
    struct RestoreLoad {
        IoResult io;
        LedgerData data;
        JsonIO::LoadReport report;
        std::uintmax_t bytes = 0;
        double seconds = 0.0;
        std::filesystem::path file;
        JsonIO::BackupExtras extras;
        std::string note;          // what kind of file it was (encrypted backup, own copy, unprotected)
        bool unprotected = false;  // an old plain JSON file: suggest deleting it afterwards
        bool wrongSecret = false;  // encrypted backup: password or recovery key was wrong
    };
    std::unique_ptr<RestoreLoad> pendingRestore;
    bool restoreFromWelcome = false;

    // Re-checking the password before an export
    PendingExport pendingExport = PendingExport::None;
    bool openReauth = false;
    std::string reauthPassword;
    std::string reauthError;
    // An encrypted backup waiting for its password
    std::filesystem::path backupFile;
    std::shared_ptr<const std::string> backupText;
    Backup::Info backupInfo;
    bool openBackupPassword = false;
    std::string backupSecret;
    std::string backupError;

    // File > Account
    AccountDialog accountDialog = AccountDialog::None;
    bool openAccountDialog = false;
    std::string acctCurrent, acctNew, acctRepeat, acctConfirmId, acctError, acctNewKey;
    bool acctKeySaved = false;
    bool acctShow = false;

    // A backup opened from the login screen (moving to a new PC)
    std::shared_ptr<const std::string> gateBackupText;

    // Logins
    std::unique_ptr<AccountStore> accounts;
    Session session;
    AuthScreen auth;
    bool anyAccounts = false;

    // Welcome screen (first run, or View > Welcome Screen)
    WelcomeScreen welcome;
    bool showWelcome = false;
    bool welcomeHasData = false;
    bool openFreshConfirm = false;
    bool openRestorePopup = false;

    // Recurring backfill confirmation
    bool openBackfill = false;
    bool backfillSuppressed = false;
    PendingOccurrences pendingBackfill;

    // Tool dialogs
    bool openRates = false;
    bool openErase = false;
    bool openShortcuts = false;
    bool openRules = false;
    bool openReport = false;
    bool openAbout = false;
    std::string aboutNotices;   // loaded on first use
    std::string newRateCode;
    double      newRateValue = 0.0;
    std::string ratesError;
    std::string newRuleKeyword;
    std::string newRuleCategory;
    std::string rulesFilter;
    std::string rulesError;
    int reportYear = 0;
    int reportMonth = 0;

    // Exchange-rate sync: a detached worker fills this shared state, so closing
    // the app never waits for the network.
    struct RateSyncState {
        std::atomic<bool> done{false};
        RateSync::Result  result;
    };
    std::shared_ptr<RateSyncState> rateSync;
    bool rateSyncUserInitiated = false;

    bool themeChangeRequested = false;
    AppTheme requestedTheme = AppTheme::DarkModern;
};
