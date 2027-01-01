#include "Tabs/BudgetTab.h"
#include "ExpenseTracker.h"
#include "ThemeManager.h"
#include "UiHelpers.h"
#include "Utils.h"
#include "Validation.h"
#include "imgui.h"
#include <algorithm>
#include <cstdio>
#include <map>

namespace {

enum class Health { NoBudget, Safe, Warning, Over };

// Exact integer thresholds: Safe < 75%, Warning 75-99%, Over >= 100% (Step 3).
Health Classify(Money spent, Money limit) {
    if (limit <= 0) return Health::NoBudget;
    if (spent >= limit) return Health::Over;
    if (spent * 100 >= limit * 75) return Health::Warning;
    return Health::Safe;
}

void HealthTag(Health h, Money spent, Money limit, const std::string& base) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    switch (h) {
        case Health::NoBudget: break;
        case Health::Safe:     Ui::Badge("On track", tk.success); break;
        case Health::Warning:  Ui::Badge("Close to limit", tk.warning); break;
        case Health::Over:
            if (spent == limit) {
                Ui::Badge("At limit", tk.danger);
            } else {
                std::string text = "Over by " + MoneyUtil::Format(spent - limit, base);
                Ui::Badge(text.c_str(), tk.danger);
            }
            break;
    }
}

ImVec4 HealthColor(Health h) {
    const ThemeTokens& tk = ThemeManager::Tokens();
    switch (h) {
        case Health::Safe:    return tk.success;
        case Health::Warning: return tk.warning;
        case Health::Over:    return tk.danger;
        case Health::NoBudget: break;
    }
    return tk.muted;
}

} // namespace

void BudgetTab::Render(AppContext& ctx) {
    const ExpenseTracker& tracker = *ctx.tracker;
    const ThemeTokens& tk = ThemeManager::Tokens();
    const std::string& base = tracker.GetBaseCurrency();
    const BudgetManager& bm = tracker.GetBudgetManager();
    const float u = ImGui::GetFontSize();
    if (selectedYear == 0) {
        selectedYear = ctx.today.year;
        selectedMonth = ctx.today.month;
    }

    ImGui::Spacing();
    Ui::MonthPicker("##budgetPeriod", selectedYear, selectedMonth, false, ctx.today);
    ImGui::SameLine();
    Ui::MutedText("All budgets are in the base currency (%s).", base.c_str());
    const int y = selectedYear, m = selectedMonth;

    ImGui::Separator();
    ImGui::Spacing();

    // ── Overall monthly budget ──
    Money overall = bm.GetOverallBudget(y, m);
    Money spentTotal = tracker.GetMonthlyTotal(y, m);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Monthly budget");
    ImGui::SameLine(u * 9);
    double committed;
    ImGui::BeginDisabled(ctx.readOnly);
    if (Ui::CommitAmountInput("##overall", MoneyUtil::ToMajor(overall), committed, u * 9, "none")) {
        Money limit;
        std::string err;
        if (Validation::ValidateAmount(committed, limit, err)) {
            ctx.Defer([y, m, limit](ExpenseTracker& t) { t.SetOverallBudget(y, m, limit); return true; });
        } else {
            ctx.Status(StatusLevel::Error, err);
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    Health overallHealth = Classify(spentTotal, overall);
    char overlay[160];
    std::snprintf(overlay, sizeof(overlay), "%s / %s", MoneyUtil::Format(spentTotal, base).c_str(),
                  overall > 0 ? MoneyUtil::Format(overall, base).c_str() : "no budget set");
    float fraction = overall > 0 ? static_cast<float>(static_cast<double>(spentTotal) / static_cast<double>(overall)) : 0.0f;
    Ui::ColoredProgressBar(fraction, HealthColor(overallHealth), ImVec2(u * 18, 0), overlay);
    ImGui::SameLine();
    HealthTag(overallHealth, spentTotal, overall, base);

    Money catSum = bm.GetCategoryBudgetSum(y, m);
    if (overall > 0 && catSum > overall) {
        ImGui::TextColored(tk.warning, "The category budgets (%s) add up to %s more than the monthly budget.",
                           MoneyUtil::Format(catSum, base).c_str(), MoneyUtil::Format(catSum - overall, base).c_str());
    }
    int excluded = tracker.CountUnconvertible(y, m);
    if (excluded > 0) {
        ImGui::TextColored(tk.warning, "%d transaction(s) are in a currency with no exchange rate and are not counted.", excluded);
    }

    ImGui::Spacing();

    // ── Category workstation ──
    auto spending = tracker.GetCategoryBreakdown(y, m);
    auto budgets = bm.GetCategoryBudgetsForMonth(y, m);
    std::map<std::string, std::string> names;   // lower -> display
    for (auto& [cat, limit] : budgets) names.emplace(Utils::ToLower(cat), cat);
    for (auto& [cat, spent] : spending) names.emplace(Utils::ToLower(cat), cat);

    const float tableH = std::max(u * 10.0f, ImGui::GetContentRegionAvail().y - u * 13.0f);
    ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV |
                            ImGuiTableFlags_ScrollY | ImGuiTableFlags_SizingFixedFit;
    if (ImGui::BeginTable("##CatBudgets", 6, flags, ImVec2(0, tableH))) {
        ImGui::TableSetupColumn("Category", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Budget", ImGuiTableColumnFlags_WidthFixed, u * 9);
        ImGui::TableSetupColumn("Spent");
        ImGui::TableSetupColumn("Left");
        ImGui::TableSetupColumn("Progress", ImGuiTableColumnFlags_WidthFixed, u * 11);
        ImGui::TableSetupColumn("Status");
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();

        for (auto& [lower, display] : names) {
            Money limit = bm.GetCategoryBudget(y, m, display);
            auto sit = spending.find(display);
            Money spent = 0;
            if (sit != spending.end()) spent = sit->second;
            else {
                for (auto& [cat, v] : spending) {
                    if (Utils::ToLower(cat) == lower) spent = v;
                }
            }
            Health h = Classify(spent, limit);

            ImGui::TableNextRow();
            ImGui::PushID(lower.c_str());
            ImGui::TableSetColumnIndex(0);
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted(display.c_str());
            ImGui::TableSetColumnIndex(1);
            ImGui::BeginDisabled(ctx.readOnly);
            if (Ui::CommitAmountInput("##limit", MoneyUtil::ToMajor(limit), committed, -FLT_MIN, "none")) {
                Money newLimit;
                std::string err;
                if (Validation::ValidateAmount(committed, newLimit, err)) {
                    std::string cat = display;
                    ctx.Defer([y, m, cat, newLimit](ExpenseTracker& t) { t.SetCategoryBudget(y, m, cat, newLimit); return true; });
                } else {
                    ctx.Status(StatusLevel::Error, err);
                }
            }
            ImGui::EndDisabled();
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(MoneyUtil::Format(spent, base).c_str());
            ImGui::TableSetColumnIndex(3);
            if (limit > 0) {
                Money left = limit - spent;
                ImGui::TextColored(left >= 0 ? tk.text : tk.danger, "%s", MoneyUtil::Format(left, base).c_str());
            } else {
                ImGui::TextDisabled("-");
            }
            ImGui::TableSetColumnIndex(4);
            if (limit > 0) {
                double pct = static_cast<double>(spent) / static_cast<double>(limit) * 100.0;
                char pctText[32];
                std::snprintf(pctText, sizeof(pctText), "%.0f%%", pct);
                Ui::ColoredProgressBar(static_cast<float>(pct / 100.0), HealthColor(h), ImVec2(-FLT_MIN, 0), pctText);
            } else {
                ImGui::TextDisabled("no budget");
            }
            ImGui::TableSetColumnIndex(5);
            HealthTag(h, spent, limit, base);
            if (limit > 0 && !ctx.readOnly) {
                ImGui::SameLine();
                if (ImGui::SmallButton("x")) {
                    std::string cat = display;
                    ctx.Defer([y, m, cat](ExpenseTracker& t) { t.SetCategoryBudget(y, m, cat, 0); return true; });
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Remove this budget");
            }
            ImGui::PopID();
        }
        if (names.empty()) {
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::TextDisabled("No spending or budgets this month yet.");
        }
        ImGui::EndTable();
    }

    // ── Add a category budget ──
    ImGui::BeginDisabled(ctx.readOnly);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Add a budget for");
    ImGui::SameLine();
    Ui::CategoryInput("##newcat", newCategory, tracker.GetCategories(), u * 12);
    ImGui::SameLine();
    Ui::AmountInput("##newlimit", newLimit, u * 8, "amount");
    ImGui::SameLine();
    if (ImGui::Button("Add")) {
        Money limit;
        addError.clear();
        if (Validation::NormalizeText(newCategory, Validation::kMaxCategoryBytes).empty()) {
            addError = "Enter a category name.";
        } else if (!Validation::ValidateAmount(newLimit, limit, addError)) {
        } else if (limit == 0) {
            addError = "Enter a budget greater than zero.";
        } else {
            std::string cat = newCategory;
            ctx.Defer([y, m, cat, limit](ExpenseTracker& t) { t.SetCategoryBudget(y, m, cat, limit); return true; });
            newCategory.clear();
            newLimit = 0.0;
        }
    }
    ImGui::EndDisabled();
    Ui::ErrorText(addError);

    // ── Year overview ──
    ImGui::Spacing();
    ImGui::Text("%d at a glance", y);
    auto monthly = tracker.GetMonthlyTotals(y);
    if (ImGui::BeginTable("##YearOverview", 13, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchSame)) {
        ImGui::TableSetupColumn("");
        for (int i = 0; i < 12; i++) ImGui::TableSetupColumn(Ui::kMonthShort[i]);
        ImGui::TableHeadersRow();
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        Ui::MutedText("Spent");
        for (int i = 0; i < 12; i++) {
            ImGui::TableSetColumnIndex(i + 1);
            Money spent = monthly[static_cast<size_t>(i)];
            Money limit = bm.GetOverallBudget(y, i + 1);
            char buf[48];
            Ui::CompactMoneyFormatter(MoneyUtil::ToMajor(spent), buf, sizeof(buf), const_cast<char*>(base.c_str()));
            ImGui::TextColored(limit > 0 ? HealthColor(Classify(spent, limit)) : tk.text, "%s", buf);
        }
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0);
        Ui::MutedText("Budget");
        for (int i = 0; i < 12; i++) {
            ImGui::TableSetColumnIndex(i + 1);
            Money limit = bm.GetOverallBudget(y, i + 1);
            if (limit <= 0) {
                ImGui::TextDisabled("-");
                continue;
            }
            char buf[48];
            Ui::CompactMoneyFormatter(MoneyUtil::ToMajor(limit), buf, sizeof(buf), const_cast<char*>(base.c_str()));
            ImGui::TextUnformatted(buf);
        }
        ImGui::EndTable();
    }
}
