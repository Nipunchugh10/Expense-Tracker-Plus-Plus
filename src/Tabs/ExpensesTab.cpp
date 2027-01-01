#include "Tabs/ExpensesTab.h"
#include "AutoCategorizer.h"
#include "CommandManager.h"
#include "ExpenseTracker.h"
#include "ThemeManager.h"
#include "UiHelpers.h"
#include "Utils.h"
#include "Validation.h"
#include "imgui.h"
#include "misc/cpp/imgui_stdlib.h"
#include <algorithm>

// ── ExpenseForm ───────────────────────────────────────────────────

void ExpenseForm::Reset(const Date& today, const std::string& defaultCurrency) {
    *this = ExpenseForm();
    date = today;
    currency = defaultCurrency;
}

void ExpenseForm::LoadFrom(const Expense& e) {
    *this = ExpenseForm();
    type = e.GetType();
    description = e.GetDescription();
    amount = MoneyUtil::ToMajor(e.GetAmount());
    date = e.GetDate();
    category = e.GetCategory();
    currency = e.GetCurrency();
    recurringRuleId = e.GetRecurringRuleId();
}

bool ExpenseForm::Build(Expense& out) {
    error.clear();
    Money m;
    if (!Validation::ValidateAmount(amount, m, error)) return false;
    Expense e(0, description, m, date, category, currency, recurringRuleId, type);
    if (!Validation::NormalizeExpense(e, error)) return false;
    if (remember) {
        std::string kw = Validation::NormalizeText(rememberKeyword, Validation::kMaxKeywordBytes);
        if (kw.size() < Validation::kMinKeywordBytes) {
            error = "The keyword to remember must be at least 3 characters.";
            return false;
        }
    }
    out = e;
    return true;
}

// ── Tab ───────────────────────────────────────────────────────────

void ExpensesTab::Render(AppContext& ctx) {
    if (!filterInitialized) {
        filterFrom = {ctx.today.year, ctx.today.month, 1};
        filterTo = ctx.today;
        filterInitialized = true;
    }

    ImGui::Spacing();
    ImGui::BeginDisabled(ctx.readOnly);
    if (ImGui::Button("+ Add transaction")) OpenAdd(ctx);
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Ctrl+N from any tab");
    ImGui::EndDisabled();
    ImGui::SameLine();
    Ui::MutedText("Double-click a row to edit it, right-click for more.");

    ImGui::Spacing();
    RenderFilterBar(ctx);
    ImGui::Separator();
    ImGui::Spacing();
    RenderTable(ctx);
}

void ExpensesTab::OpenAdd(AppContext& ctx) {
    if (ctx.readOnly || !ctx.tracker) return;
    addForm.Reset(ctx.today, ctx.tracker->GetBaseCurrency());
    openAdd = true;
}

void ExpensesTab::RenderPopups(AppContext& ctx) {
    RenderAddPopup(ctx);
    RenderEditPopup(ctx);
    RenderDeleteConfirm(ctx);
}

void ExpensesTab::RenderFilterBar(AppContext& ctx) {
    const ExpenseTracker& tracker = *ctx.tracker;
    const float u = ImGui::GetFontSize();

    ImGui::SetNextItemWidth(u * 14);
    ImGui::InputTextWithHint("##Search", "Search", &filter.searchText);

    ImGui::SameLine();
    const char* typeNames[] = {"All types", "Expenses", "Income", "Transfers", "Subscriptions", "Savings"};
    int typeIdx = filter.type + 1;
    ImGui::SetNextItemWidth(u * 8);
    if (ImGui::Combo("##Type", &typeIdx, typeNames, IM_ARRAYSIZE(typeNames))) filter.type = typeIdx - 1;

    ImGui::SameLine();
    ImGui::SetNextItemWidth(u * 10);
    if (ImGui::BeginCombo("##FilterCat", filter.category.empty() ? "All categories" : filter.category.c_str())) {
        if (ImGui::Selectable("All categories", filter.category.empty())) filter.category.clear();
        for (auto& cat : tracker.GetCategories()) {
            if (ImGui::Selectable(cat.c_str(), filter.category == cat)) filter.category = cat;
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    const char* periodNames[] = {"All time", "This month", "Last month", "This year", "Last year", "Custom dates"};
    int periodIdx = static_cast<int>(period);
    ImGui::SetNextItemWidth(u * 8);
    if (ImGui::Combo("##Period", &periodIdx, periodNames, IM_ARRAYSIZE(periodNames))) {
        period = static_cast<PeriodPreset>(periodIdx);
    }
    if (period == PeriodPreset::Custom) {
        ImGui::SameLine();
        Ui::DateInput("##filterFrom", filterFrom);
        ImGui::SameLine();
        ImGui::TextUnformatted("to");
        ImGui::SameLine();
        Ui::DateInput("##filterTo", filterTo);
    }

    ImGui::SameLine();
    const bool moreActive = !filter.currency.empty() || filterMin != 0.0 || filterMax != 0.0;
    std::string moreLabel = std::string(showMoreFilters ? "Fewer filters" : "More filters") + (moreActive ? " (on)" : "");
    if (ImGui::Button((moreLabel + "###more").c_str())) showMoreFilters = !showMoreFilters;

    const bool anyActive = moreActive || !filter.searchText.empty() || filter.type >= 0 || !filter.category.empty() ||
                           period != PeriodPreset::AllTime;
    if (anyActive) {
        ImGui::SameLine();
        if (ImGui::Button("Clear filters")) {
            filter.Reset();
            period = PeriodPreset::AllTime;
            filterMin = filterMax = 0.0;
        }
    }

    if (showMoreFilters) {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Currency");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(u * 7);
        if (ImGui::BeginCombo("##FilterCur", filter.currency.empty() ? "All" : filter.currency.c_str())) {
            if (ImGui::Selectable("All", filter.currency.empty())) filter.currency.clear();
            for (auto& cur : tracker.GetCurrencyOptions()) {
                if (ImGui::Selectable(cur.c_str(), filter.currency == cur)) filter.currency = cur;
            }
            ImGui::EndCombo();
        }
        ImGui::SameLine(0, u * 1.5f);
        ImGui::TextUnformatted("Amount between");
        ImGui::SameLine();
        Ui::AmountInput("##amtMin", filterMin, u * 6, "any");
        ImGui::SameLine();
        ImGui::TextUnformatted("and");
        ImGui::SameLine();
        Ui::AmountInput("##amtMax", filterMax, u * 6, "any");
    }
}

void ExpensesTab::RenderTable(AppContext& ctx) {
    const ExpenseTracker& tracker = *ctx.tracker;
    const ThemeTokens& tk = ThemeManager::Tokens();

    FilterCriteria f = filter;
    if (period == PeriodPreset::Custom) {
        f.dateFrom = filterFrom;
        f.dateTo = filterTo;
    } else {
        PresetRange(period, ctx.today, f.dateFrom, f.dateTo);
    }
    std::string ignore;
    Money minM = 0, maxM = MoneyUtil::kMaxAmount;
    if (!Validation::ValidateAmount(filterMin, minM, ignore)) minM = 0;
    if (filterMax > 0.0 && !Validation::ValidateAmount(filterMax, maxM, ignore)) maxM = MoneyUtil::kMaxAmount;
    f.amountMin = minM;
    f.amountMax = maxM;
    if (f.Normalize()) Ui::MutedText("The first value was larger than the second, so they were swapped.");

    // Filtering and footer totals are recomputed only when the data or the
    // filter changes, not every frame (large ledgers stay responsive).
    bool resort = false;
    if (tracker.GetRevision() != cachedRevision || f != cachedFilter) {
        rows = tracker.GetFilteredExpenses(f);
        cachedRevision = tracker.GetRevision();
        cachedFilter = f;
        resort = true;
        footerSpent = footerEarned = footerSaved = 0;
        footerExcluded = 0;
        for (auto* e : rows) {
            Money v;
            if (!tracker.ToBase(*e, v)) { if (!e->IsSavings()) footerExcluded++; continue; }
            if (e->IsSpending()) footerSpent += v;
            else if (e->IsIncome()) footerEarned += v;
            else if (e->IsSavings()) footerSaved += v;
        }
    }

    ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersOuter | ImGuiTableFlags_BordersInnerV |
                            ImGuiTableFlags_Resizable | ImGuiTableFlags_Sortable | ImGuiTableFlags_ScrollY |
                            ImGuiTableFlags_SizingFixedFit;
    float tableHeight = ImGui::GetContentRegionAvail().y - ImGui::GetFrameHeightWithSpacing() * 1.3f;
    if (tableHeight < 100.0f) tableHeight = 100.0f;

    if (ImGui::BeginTable("##ExpenseTable", 6, flags, ImVec2(0, tableHeight))) {
        // User IDs are the sort keys used by SortRows (1 date, 2 type, 3 description, 4 amount, 6 category).
        ImGui::TableSetupColumn("Date", ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending, 0, 1);
        ImGui::TableSetupColumn("Type", 0, 0, 2);
        ImGui::TableSetupColumn("Description", ImGuiTableColumnFlags_WidthStretch, 0, 3);
        ImGui::TableSetupColumn("Amount", ImGuiTableColumnFlags_PreferSortDescending, 0, 4);
        ImGui::TableSetupColumn("Category", 0, 0, 6);
        ImGui::TableSetupColumn("", ImGuiTableColumnFlags_NoSort, 0, 7);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();

        if (ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs()) {
            if (specs->SpecsCount > 0) {
                sortCol = static_cast<int>(specs->Specs[0].ColumnUserID);
                sortAsc = specs->Specs[0].SortDirection == ImGuiSortDirection_Ascending;
            }
            specs->SpecsDirty = false;
        }
        if (resort || sortCol != sortedCol || sortAsc != sortedAsc) {
            SortRows();
            sortedCol = sortCol;
            sortedAsc = sortAsc;
        }

        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()));
        while (clipper.Step()) {
            for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; i++) {
                const Expense* e = rows[static_cast<size_t>(i)];
                ImGui::TableNextRow();
                ImGui::PushID(e->GetID());

                // The date cell is a row-wide selectable: double-click edits, right-click shows a menu.
                ImGui::TableSetColumnIndex(0);
                const std::string dateText = e->GetDate().ToString();
                ImGui::Selectable(dateText.c_str(), false,
                                  ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowOverlap |
                                      ImGuiSelectableFlags_AllowDoubleClick);
                if (!ctx.readOnly && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    editForm.LoadFrom(*e);
                    editID = e->GetID();
                    openEdit = true;
                }
                if (ImGui::BeginPopupContextItem("##rowMenu")) {
                    ImGui::BeginDisabled(ctx.readOnly);
                    if (ImGui::MenuItem("Edit")) {
                        editForm.LoadFrom(*e);
                        editID = e->GetID();
                        openEdit = true;
                    }
                    if (ImGui::MenuItem("Duplicate (dated today)")) {
                        addForm.LoadFrom(*e);
                        addForm.date = ctx.today;
                        addForm.recurringRuleId = 0;
                        openAdd = true;
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Delete...")) {
                        deleteID = e->GetID();
                        deleteLabel = e->GetDescription() + " (" + MoneyUtil::Format(e->GetAmount(), e->GetCurrency()) + ")";
                        openDelete = true;
                    }
                    ImGui::EndDisabled();
                    ImGui::EndPopup();
                }
                ImGui::TableSetColumnIndex(1);
                const ImVec4& typeColor = e->IsIncome() ? tk.income : e->IsTransfer() ? tk.transfer
                                        : e->IsSubscription() ? tk.accent : e->IsSavings() ? tk.savings : tk.muted;
                if (e->IsIncome()) Ui::Badge("INCOME", typeColor);
                else if (e->IsTransfer()) Ui::Badge("TRANSFER", typeColor);
                else if (e->IsSubscription()) Ui::Badge("SUBSCRIPTION", typeColor);
                else if (e->IsSavings()) Ui::Badge("SAVINGS", typeColor);
                else ImGui::TextColored(typeColor, "Expense");
                ImGui::TableSetColumnIndex(2);
                ImGui::TextUnformatted(e->GetDescription().c_str());
                if (e->GetRecurringRuleId() != 0) {
                    ImGui::SameLine();
                    Ui::MutedText("(recurring)");
                }
                ImGui::TableSetColumnIndex(3);
                {
                    // Right-aligned so amounts line up.
                    std::string amount = (e->IsIncome() ? "+" : (e->IsSpending() || e->IsSavings()) ? "-" : "") +
                                         MoneyUtil::Format(e->GetAmount(), e->GetCurrency());
                    float pad = ImGui::GetColumnWidth() - ImGui::CalcTextSize(amount.c_str()).x;
                    if (pad > 0) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + pad);
                    const ImVec4& c = e->IsIncome() ? tk.income : (e->IsSpending() || e->IsSavings()) ? tk.expense : tk.transfer;
                    ImGui::TextColored(c, "%s", amount.c_str());
                }
                ImGui::TableSetColumnIndex(4);
                ImGui::TextUnformatted(e->GetCategory().c_str());
                ImGui::TableSetColumnIndex(5);
                ImGui::BeginDisabled(ctx.readOnly);
                if (ImGui::SmallButton("Edit")) {
                    editForm.LoadFrom(*e);
                    editID = e->GetID();
                    openEdit = true;
                }
                ImGui::SameLine();
                if (ImGui::SmallButton("Delete")) {
                    deleteID = e->GetID();
                    deleteLabel = e->GetDescription() + " (" + MoneyUtil::Format(e->GetAmount(), e->GetCurrency()) + ")";
                    openDelete = true;
                }
                ImGui::EndDisabled();
                ImGui::PopID();
            }
        }
        ImGui::EndTable();
    }

    // Footer: totals of the visible rows in the base currency (cached above).
    const Money spent = footerSpent, earned = footerEarned;
    const int excluded = footerExcluded;
    const std::string& base = tracker.GetBaseCurrency();
    ImGui::Text("%d shown", static_cast<int>(rows.size()));
    ImGui::SameLine();
    ImGui::TextColored(tk.expense, "  Spent %s", MoneyUtil::Format(spent, base).c_str());
    ImGui::SameLine();
    ImGui::TextColored(tk.income, "  Received %s", MoneyUtil::Format(earned, base).c_str());
    {
        // Always this calendar month's savings, whatever the filter shows.
        Money monthSaved = tracker.GetTotal(ctx.today.year, ctx.today.month, TransactionType::Savings).amount;
        ImGui::SameLine();
        ImGui::TextColored(tk.savings, "  Saved in %s %s", Ui::kMonthNames[ctx.today.month - 1],
                           MoneyUtil::Format(monthSaved, base).c_str());
    }
    if (excluded > 0) {
        ImGui::SameLine();
        ImGui::TextColored(tk.warning, "  (%d in a currency with no exchange rate are not counted)", excluded);
    }
}

void ExpensesTab::SortRows() {
    auto idCmp = [](const Expense* a, const Expense* b) { return (a->GetID() > b->GetID()) - (a->GetID() < b->GetID()); };
    auto finish = [&](int r, const Expense* a, const Expense* b) {
        if (r == 0) r = idCmp(a, b);
        return sortAsc ? r < 0 : r > 0;
    };
    if (sortCol == 3 || sortCol == 6) {
        // Text columns: lower-case each key once instead of on every comparison.
        std::vector<std::pair<std::string, const Expense*>> keyed;
        keyed.reserve(rows.size());
        for (auto* e : rows) keyed.emplace_back(Utils::ToLower(sortCol == 3 ? e->GetDescription() : e->GetCategory()), e);
        std::sort(keyed.begin(), keyed.end(), [&](const auto& a, const auto& b) {
            return finish(a.first.compare(b.first), a.second, b.second);
        });
        for (size_t i = 0; i < keyed.size(); i++) rows[i] = keyed[i].second;
        return;
    }
    std::sort(rows.begin(), rows.end(), [&](const Expense* a, const Expense* b) {
        int r = 0;
        switch (sortCol) {
            case 0: r = idCmp(a, b); break;
            case 1: r = (a->GetDate().ToInt() > b->GetDate().ToInt()) - (a->GetDate().ToInt() < b->GetDate().ToInt()); break;
            case 2: r = static_cast<int>(a->GetType()) - static_cast<int>(b->GetType()); break;
            case 4: r = (a->GetAmount() > b->GetAmount()) - (a->GetAmount() < b->GetAmount()); break;
            case 5: r = a->GetCurrency().compare(b->GetCurrency()); break;
            default: break;
        }
        return finish(r, a, b);
    });
}

void ExpensesTab::RenderFormFields(AppContext& ctx, ExpenseForm& form, bool isEdit) {
    const ExpenseTracker& tracker = *ctx.tracker;
    const ThemeTokens& tk = ThemeManager::Tokens();
    const float u = ImGui::GetFontSize();
    const float w = u * 20;

    // Type toggle
    const TransactionType types[] = {TransactionType::Expense, TransactionType::Subscription, TransactionType::Income,
                                     TransactionType::Transfer, TransactionType::Savings};
    constexpr int kTypes = static_cast<int>(sizeof(types) / sizeof(types[0]));
    const float typeW = std::max(u * 5.0f, (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * (kTypes - 1)) / kTypes);
    for (int i = 0; i < kTypes; i++) {
        if (i) ImGui::SameLine();
        bool selected = form.type == types[i];
        const ImVec4& color = types[i] == TransactionType::Income ? tk.income
                            : types[i] == TransactionType::Transfer ? tk.transfer
                            : types[i] == TransactionType::Subscription ? tk.accent
                            : types[i] == TransactionType::Savings ? tk.savings : tk.expense;
        if (selected) {
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(color.x, color.y, color.z, 0.55f));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(color.x, color.y, color.z, 0.70f));
        }
        if (ImGui::Button(TransactionTypeLabel(types[i]), ImVec2(typeW, 0))) form.type = types[i];
        if (selected) ImGui::PopStyleColor(2);
    }
    if (form.type == TransactionType::Transfer)
        Ui::MutedText("Money sent to another account or person. Counted as spending in totals, budgets and charts.");
    if (form.type == TransactionType::Savings)
        Ui::MutedText("Money you set aside. Shown as an outflow and as \"Saved\" on the Dashboard, but not counted as spending or in budgets.");
    if (isEdit && form.recurringRuleId != 0) Ui::MutedText("Generated by a subscription; edits apply to this occurrence only.");

    ImGui::SetNextItemWidth(w);
    if (ImGui::IsWindowAppearing() || focusDescription) ImGui::SetKeyboardFocusHere();
    focusDescription = false;
    if (ImGui::InputTextWithHint("Description", "e.g. Uber to airport", &form.description)) {
        if ((form.category.empty() || form.categoryAutoFilled) && ctx.categorizer) {
            std::string kw;
            std::string suggestion = ctx.categorizer->SuggestCategory(form.description, &kw);
            if (!suggestion.empty()) {
                form.category = suggestion;
                form.categoryAutoFilled = true;
                form.matchedKeyword = kw;
            } else if (form.categoryAutoFilled) {
                form.category.clear();
                form.categoryAutoFilled = false;
                form.matchedKeyword.clear();
            }
        }
        if (!form.remember) form.rememberKeyword = AutoCategorizer::SuggestKeyword(form.description);
    }

    Ui::AmountInput("Amount", form.amount, w);

    Ui::DateInput("Date", form.date);

    if (Ui::CategoryInput("Category", form.category, tracker.GetCategories(), w)) {
        form.categoryAutoFilled = false;
        form.matchedKeyword.clear();
    }
    if (form.categoryAutoFilled && !form.matchedKeyword.empty()) {
        Ui::MutedText("Suggested because the description contains \"%s\".", form.matchedKeyword.c_str());
    }

    Ui::CurrencyCombo("Currency", form.currency, tracker.GetCurrencyOptions(), u * 7);

    // Offer to remember a category only when the user picked it (not when it was suggested).
    const bool canRemember = !form.category.empty() && !form.categoryAutoFilled && !form.description.empty();
    if (!canRemember) form.remember = false;
    if (canRemember) {
        ImGui::AlignTextToFramePadding();
        ImGui::Checkbox("Next time, use this category for descriptions containing", &form.remember);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(u * 8);
        ImGui::InputTextWithHint("##kw", "word", &form.rememberKeyword);
    }

    Ui::ErrorText(form.error);
}

void ExpensesTab::ApplyRememberRule(AppContext& ctx, const ExpenseForm& form) {
    if (!form.remember || !ctx.categorizer) return;
    std::string err;
    if (ctx.categorizer->AddRule(form.rememberKeyword, form.category, err)) {
        if (ctx.saveCategorizer) ctx.saveCategorizer();
    } else {
        ctx.Status(StatusLevel::Warning, err);
    }
}

void ExpensesTab::RenderAddPopup(AppContext& ctx) {
    if (openAdd) {
        ImGui::OpenPopup("Add Transaction");
        openAdd = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Add Transaction", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        if (ImGui::IsWindowAppearing()) lastAdded.clear();
        RenderFormFields(ctx, addForm, false);
        if (!lastAdded.empty()) Ui::MutedText("Added: %s", lastAdded.c_str());
        ImGui::Separator();
        const float bw = ImGui::GetFontSize() * 7;
        bool addAndClose = ImGui::Button("Add", ImVec2(bw, 0)) || Ui::SubmitShortcutPressed();
        ImGui::SameLine();
        bool addAndNext = ImGui::Button("Add & next", ImVec2(bw, 0));
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Adds this one and keeps the window open for the next");
        if (addAndClose || addAndNext) {
            Expense e;
            if (addForm.Build(e)) {
                ApplyRememberRule(ctx, addForm);
                ctx.DeferCommand([e](ExpenseTracker& t) { return std::make_unique<AddExpenseCommand>(t, e); });
                if (addAndNext) {
                    // Keep type, date and currency; start the next entry with an empty description and amount.
                    lastAdded = e.GetDescription() + " (" + MoneyUtil::Format(e.GetAmount(), e.GetCurrency()) + ")";
                    ExpenseForm next;
                    next.type = addForm.type;
                    next.date = addForm.date;
                    next.currency = addForm.currency;
                    addForm = next;
                    focusDescription = true;
                } else {
                    ImGui::CloseCurrentPopup();
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void ExpensesTab::RenderEditPopup(AppContext& ctx) {
    if (openEdit) {
        ImGui::OpenPopup("Edit Transaction");
        openEdit = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Edit Transaction", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        RenderFormFields(ctx, editForm, true);
        ImGui::Separator();
        const float bw = ImGui::GetFontSize() * 7;
        if (ImGui::Button("Save", ImVec2(bw, 0)) || Ui::SubmitShortcutPressed()) {
            Expense e;
            if (editForm.Build(e)) {
                e.SetID(editID);
                ApplyRememberRule(ctx, editForm);
                ctx.DeferCommand([e](ExpenseTracker& t) { return std::make_unique<UpdateExpenseCommand>(t, e); });
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}

void ExpensesTab::RenderDeleteConfirm(AppContext& ctx) {
    if (openDelete) {
        ImGui::OpenPopup("Delete Transaction?");
        openDelete = false;
    }
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (ImGui::BeginPopupModal("Delete Transaction?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextUnformatted("Delete this transaction?");
        ImGui::TextWrapped("%s", deleteLabel.c_str());
        Ui::MutedText("You can undo this with Ctrl+Z.");
        ImGui::Spacing();
        const float bw = ImGui::GetFontSize() * 7;
        if (Ui::DangerButton("Delete", ImVec2(bw, 0))) {
            int id = deleteID;
            ctx.DeferCommand([id](ExpenseTracker& t) { return std::make_unique<DeleteExpenseCommand>(t, id); });
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel", ImVec2(bw, 0)) || ImGui::IsKeyPressed(ImGuiKey_Escape, false)) {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
}
