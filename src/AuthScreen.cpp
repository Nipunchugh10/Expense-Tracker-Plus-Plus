#include "AuthScreen.h"
#include "Accounts.h"
#include "ThemeManager.h"
#include "UiHelpers.h"
#include "Vault.h"
#include "WelcomeScreen.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include <algorithm>
#include <cmath>

namespace {
constexpr int kFreeTries = 5;            // wrong logins before waiting
constexpr double kMaxWaitSeconds = 300.0;
} // namespace

void AuthScreen::Show(Page p) {
    page = p;
    error.clear();
    focusFirst = true;
    showPassword = false;
    copied = false;
    if (p != Page::Recovery) recoverySaved = false;
    if (p != Page::OpenBackup) {
        needNewId = false;
        newLoginId.clear();
        backupLabel.clear();
    }
    ClearSecrets();
}

void AuthScreen::ClearSecrets() {
    Vault::Wipe(password);
    Vault::Wipe(repeat);
    Vault::Wipe(recoveryInput);
}

void AuthScreen::ClearRecoveryKey() {
    Vault::Wipe(recoveryKey);
}

void AuthScreen::LoginFailed() {
    failedAttempts++;
    if (failedAttempts >= kFreeTries) {
        double wait = std::min(kMaxWaitSeconds, 5.0 * std::pow(2.0, failedAttempts - kFreeTries));
        lockedUntil = ImGui::GetTime() + wait;
    }
}

void AuthScreen::LoginSucceeded() {
    failedAttempts = 0;
    lockedUntil = 0.0;
}

// ── Small widgets ─────────────────────────────────────────────────

bool AuthScreen::Field(const char* label, const char* id, std::string& value, bool secret, const char* hint) {
    ImGui::TextUnformatted(label);
    ImGui::SetNextItemWidth(fieldWidth);
    if (focusFirst && value.empty()) {
        ImGui::SetKeyboardFocusHere();
        focusFirst = false;
    }
    ImGuiInputTextFlags flags = secret && !showPassword ? ImGuiInputTextFlags_Password : ImGuiInputTextFlags_None;
    bool changed = ImGui::InputTextWithHint(id, hint, &value, flags);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
    return changed;
}

void AuthScreen::StrengthBar(float width) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    const int s = AccountStore::PasswordStrength(password);
    static const char* const kLabels[] = {"At least 8 characters", "Weak: longer is safer", "Okay", "Strong"};
    const ImVec4& color = s <= 1 ? tk.danger : s == 2 ? tk.warning : tk.success;
    float fraction = password.empty() ? 0.0f : 0.25f + 0.25f * static_cast<float>(s);
    Ui::ColoredProgressBar(fraction, color, ImVec2(width, ImGui::GetFontSize() * 0.4f), "");
    Ui::MutedText("%s", kLabels[std::clamp(s, 0, 3)]);
}

bool AuthScreen::LinkButton(const char* label) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    ImGui::PushStyleColor(ImGuiCol_Text, tk.accent);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    bool hovered = ImGui::IsItemHovered();
    if (hovered) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImVec2 a = ImGui::GetItemRectMin(), b = ImGui::GetItemRectMax();
        ImGui::GetWindowDrawList()->AddLine(ImVec2(a.x, b.y), b, ImGui::GetColorU32(tk.accent), 1.0f);
    }
    return hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
}

// ── Pages ─────────────────────────────────────────────────────────

AuthScreen::Request AuthScreen::Render(float width, float height, bool anyAccounts) {
    const float fs = ImGui::GetFontSize();
    const float colW = std::min(width - fs * 5.0f, fs * 26.0f);
    const float x = (width - colW) * 0.5f;
    fieldWidth = colW;
    ImGui::SetCursorPos(ImVec2(x, std::max(fs * 3.0f, height * 0.5f - fs * 14.0f)));
    ImGui::BeginGroup();
    ImGui::PushItemWidth(colW);
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + colW);
    Request r = Request::None;
    switch (page) {
        case Page::Choose:   r = RenderChoose(colW, anyAccounts); break;
        case Page::Create:   r = RenderCreate(colW, false, anyAccounts); break;
        case Page::Protect:  r = RenderCreate(colW, true, anyAccounts); break;
        case Page::Login:    r = RenderLogin(colW); break;
        case Page::Forgot:   r = RenderForgot(colW); break;
        case Page::Recovery: r = RenderRecovery(colW); break;
        case Page::OpenBackup: r = RenderOpenBackup(colW); break;
    }
    ImGui::PopTextWrapPos();
    ImGui::PopItemWidth();
    ImGui::EndGroup();
    return r;
}

static void Title(const char* title, const char* subtitle) {
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.75f);
    ImGui::TextUnformatted(title);
    ImGui::PopFont();
    if (subtitle) Ui::MutedText("%s", subtitle);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 1.0f));
}

AuthScreen::Request AuthScreen::RenderChoose(float colW, bool anyAccounts) {
    Title("Let's get you set up", "Choose how you would like to begin.");
    if (WelcomeScreen::Card("##new", 0, "New user, fresh start",
                            "Create your Login ID and password, then start with an empty ledger.", colW)) {
        Show(Page::Create);
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.8f));
    if (WelcomeScreen::Card("##login", 2, "Log in",
                            anyAccounts ? "Enter your Login ID and password."
                                        : "No login has been created on this PC yet. Choose \"New user\" first.",
                            colW)) {
        Show(Page::Login);
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 1.2f));
    Ui::MutedText("Moving from another computer?");
    ImGui::SameLine();
    Request r = Request::None;
    if (LinkButton("Open a backup")) {
        backPage = Page::Choose;
        r = Request::PickBackup;
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
    Ui::MutedText("Your data stays on this computer, encrypted with your password.");
    return r;
}

AuthScreen::Request AuthScreen::RenderCreate(float colW, bool protect, bool anyAccounts) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    if (protect) {
        Title("Protect your data", nullptr);
        ImGui::TextWrapped("This version keeps your money data encrypted behind a login, so nobody can read it "
                           "without your password, not even by copying the files.");
        if (!protectNote.empty()) Ui::MutedText("%s", protectNote.c_str());
        ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.6f));
    } else {
        Title("Create your login", "Several people can use this PC, each with their own private data.");
    }

    Field("Login ID", "##id", loginId, false, "e.g. Nipun");
    Field("Password", "##pw", password, true, "at least 8 characters");
    StrengthBar(colW);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
    Field("Repeat password", "##pw2", repeat, true);
    ImGui::Checkbox("Show password", &showPassword);

    if (protect && hasOldCopy) {
        ImGui::Checkbox("Also delete the old unprotected copy in AppData", &deleteOldCopy);
        Ui::MutedText("Left there by the version downloaded from GitHub.");
    }
    Ui::ErrorText(error);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));

    bool submit = ImGui::Button(protect ? "Protect my data" : "Create login", ImVec2(colW, 0)) || Ui::SubmitShortcutPressed();
    if (submit) {
        std::string id, err;
        if (!AccountStore::ValidateLoginId(loginId, id, err) || !AccountStore::ValidatePassword(password, err)) {
            error = err;
        } else if (repeat != password) {
            error = "The two passwords are not the same.";
        } else {
            error.clear();
            return Request::Create;
        }
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_Text, tk.muted);
    ImGui::TextWrapped("Your password is never stored. If you forget it, the recovery key shown next is the only way "
                       "back in.");
    ImGui::PopStyleColor();
    if (!protect) {
        ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
        if (LinkButton("Back")) Show(anyAccounts ? Page::Login : Page::Choose);
    }
    return Request::None;
}

AuthScreen::Request AuthScreen::RenderLogin(float colW) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    Title("Log in", "Enter your Login ID and password.");
    Field("Login ID", "##id", loginId, false);
    Field("Password", "##pw", password, true);
    ImGui::Checkbox("Show password", &showPassword);
    Ui::ErrorText(error);

    const double wait = lockedUntil - ImGui::GetTime();
    if (wait > 0) {
        ImGui::TextColored(tk.warning, "Too many wrong tries. Try again in %d s.", static_cast<int>(std::ceil(wait)));
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
    ImGui::BeginDisabled(wait > 0);
    bool submit = ImGui::Button("Log in", ImVec2(colW, 0)) || (wait <= 0 && Ui::SubmitShortcutPressed());
    ImGui::EndDisabled();
    if (submit && wait <= 0) {
        if (loginId.empty() || password.empty()) {
            error = "Enter your Login ID and password.";
        } else {
            error.clear();
            return Request::Login;
        }
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.8f));
    if (LinkButton("Forgot password?")) {
        std::string keepId = loginId;
        Show(Page::Forgot);
        loginId = keepId;
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
    if (LinkButton("New user? Create a login")) Show(Page::Create);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
    if (LinkButton("Moving from another computer? Open a backup")) {
        backPage = Page::Login;
        return Request::PickBackup;
    }
    return Request::None;
}

AuthScreen::Request AuthScreen::RenderOpenBackup(float colW) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    Title("Open your backup", backupLabel.c_str());
    ImGui::TextWrapped("Enter the password of that login, or its recovery key. Your login is set up on this PC with "
                       "the same password and recovery key.");
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.5f));
    if (needNewId) {
        ImGui::TextColored(tk.warning, "That Login ID is already used on this PC.");
        Field("New Login ID for this backup", "##newid", newLoginId, false, "e.g. Nipun 2");
    }
    Field("Password or recovery key", "##secret", password, true);
    ImGui::Checkbox("Show", &showPassword);
    Ui::ErrorText(error);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
    if (ImGui::Button("Open backup", ImVec2(colW, 0)) || Ui::SubmitShortcutPressed()) {
        if (password.empty()) {
            error = "Enter the password or recovery key.";
        } else if (needNewId && newLoginId.empty()) {
            error = "Choose a new Login ID.";
        } else {
            error.clear();
            return Request::ImportBackup;
        }
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.6f));
    if (LinkButton("Cancel")) Show(backPage);
    return Request::None;
}

AuthScreen::Request AuthScreen::RenderForgot(float colW) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    Title("Forgot your password?", "Use the recovery key you saved when you created your login.");
    Field("Login ID", "##id", loginId, false);
    Field("Recovery key", "##rk", recoveryInput, false, "XXXX-XXXX-XXXX-XXXX-XXXX-XXXX");
    Field("New password", "##pw", password, true, "at least 8 characters");
    StrengthBar(colW);
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.3f));
    Field("Repeat new password", "##pw2", repeat, true);
    ImGui::Checkbox("Show password", &showPassword);
    Ui::ErrorText(error);

    const double wait = lockedUntil - ImGui::GetTime();
    if (wait > 0) ImGui::TextColored(tk.warning, "Too many wrong tries. Try again in %d s.", static_cast<int>(std::ceil(wait)));
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
    ImGui::BeginDisabled(wait > 0);
    bool submit = ImGui::Button("Set new password", ImVec2(colW, 0)) || (wait <= 0 && Ui::SubmitShortcutPressed());
    ImGui::EndDisabled();
    if (submit && wait <= 0) {
        std::string err, normalized;
        if (loginId.empty() || recoveryInput.empty()) {
            error = "Enter your Login ID and recovery key.";
        } else if (!Vault::NormalizeRecoveryKey(recoveryInput, normalized)) {
            error = "A recovery key has 24 letters and digits, like K7QM-29XD-P14R-8WZN-ABCD-EFGH.";
        } else if (!AccountStore::ValidatePassword(password, err)) {
            error = err;
        } else if (repeat != password) {
            error = "The two passwords are not the same.";
        } else {
            error.clear();
            Vault::Wipe(normalized);
            return Request::Reset;
        }
        Vault::Wipe(normalized);
    }
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_Text, tk.muted);
    ImGui::TextWrapped("Lost the recovery key too? Then this login's data cannot be opened by anyone. That is what "
                       "keeps it safe from others.");
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, ImGui::GetFontSize() * 0.4f));
    if (LinkButton("Back to Log in")) {
        std::string keepId = loginId;
        Show(Page::Login);
        loginId = keepId;
    }
    return Request::None;
}

AuthScreen::Request AuthScreen::RenderRecovery(float colW) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    const float fs = ImGui::GetFontSize();
    Title("Save your recovery key", nullptr);
    ImGui::TextWrapped("If you ever forget your password, this key is the only way back into your data. "
                       "It is shown only now.");
    ImGui::Dummy(ImVec2(0, fs * 0.6f));

    // The key in a framed box, large.
    ImGui::PushStyleColor(ImGuiCol_ChildBg, tk.cardBg);
    ImGui::BeginChild("##rkbox", ImVec2(colW, fs * 3.6f), ImGuiChildFlags_Borders, ImGuiWindowFlags_NoScrollbar);
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 1.55f);
    float tw = ImGui::CalcTextSize(recoveryKey.c_str()).x;
    ImGui::SetCursorPos(ImVec2(std::max(0.0f, (colW - tw) * 0.5f), fs * 0.9f));
    ImGui::TextColored(tk.accent, "%s", recoveryKey.c_str());
    ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float half = (colW - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button(copied ? "Copied" : "Copy", ImVec2(half, 0))) {
        ImGui::SetClipboardText(recoveryKey.c_str());
        copied = true;
    }
    ImGui::SameLine();
    Request r = Request::None;
    if (ImGui::Button("Save as a text file...", ImVec2(half, 0))) r = Request::SaveRecoveryFile;
    ImGui::Dummy(ImVec2(0, fs * 0.6f));

    ImGui::PushStyleColor(ImGuiCol_Text, tk.muted);
    ImGui::TextWrapped("Keep it somewhere other than this PC: write it down, print it, or save it on a pendrive or "
                       "in your phone's notes.");
    ImGui::PopStyleColor();
    ImGui::Dummy(ImVec2(0, fs * 0.4f));
    ImGui::Checkbox("I have saved my recovery key", &recoverySaved);
    Ui::ErrorText(error);
    ImGui::Dummy(ImVec2(0, fs * 0.4f));
    ImGui::BeginDisabled(!recoverySaved);
    if (ImGui::Button("Continue", ImVec2(colW, 0))) r = Request::RecoveryDone;
    ImGui::EndDisabled();
    return r;
}
