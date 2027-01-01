// Dates, money, validation, filters (Phase 0 groups B and C).
#include "TestFramework.h"
#include "TestHelpers.h"
#include "FilterCriteria.h"
#include "Utils.h"
#include "Validation.h"
#include <cmath>
#include <limits>

TEST_CASE("Date parsing is strict and never throws") {
    Date d;
    CHECK(Date::TryParse("2024-02-29", d));
    CHECK(d.year == 2024 && d.month == 2 && d.day == 29);
    CHECK(!Date::TryParse("2023-02-29", d));
    CHECK(!Date::TryParse("abcd-ef-gh", d));
    CHECK(!Date::TryParse("2025-13-01", d));
    CHECK(!Date::TryParse("2025-1-1", d));
    CHECK(!Date::TryParse("1899-12-31", d));
    CHECK(!Date::TryParse("", d));
    CHECK((Date{2100, 12, 31}.IsValid()));
    CHECK(!(Date{2025, 4, 31}.IsValid()));
}

TEST_CASE("Day numbers round-trip across the supported range") {
    for (Date d = {1900, 1, 1}; d.year < 2101; d = Utils::AddDays(d, 97)) {
        CHECK(Utils::FromDayNumber(Utils::ToDayNumber(d)) == d);
    }
    CHECK_EQ(Utils::DaysBetween(Date{2024, 2, 28}, Date{2024, 3, 1}), 2LL);
    CHECK(Utils::AddMonths(Date{2025, 1, 31}, 1) == (Date{2025, 2, 28}));
    CHECK(Utils::AddMonths(Date{2025, 12, 15}, 1) == (Date{2026, 1, 15}));
}

TEST_CASE("Money parsing is locale-independent and exact") {
    Money m = 0;
    CHECK(MoneyUtil::ParseDecimal("12345678.90", m) && m == 1234567890);
    CHECK(MoneyUtil::ParseDecimal("1,234.5", m) && m == 123450);
    CHECK(MoneyUtil::ParseDecimal("0.105", m) && m == 11);
    CHECK(MoneyUtil::ParseDecimal("-3", m) && m == -300);
    CHECK(!MoneyUtil::ParseDecimal("1.2.3", m));
    CHECK(!MoneyUtil::ParseDecimal("abc", m));
    CHECK(!MoneyUtil::ParseDecimal("", m));
    CHECK_EQ(MoneyUtil::ToDecimalString(1234567890), std::string("12345678.90"));
    CHECK_EQ(MoneyUtil::ToDecimalString(-5), std::string("-0.05"));
}

TEST_CASE("Amounts in other countries' formats are read exactly or refused, never misread") {
    using MoneyUtil::DecimalMark;
    Money m = 0;
    // The 2.0.3 bug: "12,50" silently became 1,250.00. With '.' as the decimal mark it is now refused.
    CHECK(!MoneyUtil::ParseAmount("12,50", DecimalMark::Dot, m));
    CHECK(!MoneyUtil::ParseDecimal("12,50", m));
    CHECK(MoneyUtil::ParseAmount("12,50", DecimalMark::Comma, m) && m == 1250);
    CHECK(MoneyUtil::ParseAmount("1.234,56", DecimalMark::Comma, m) && m == 123456);
    CHECK(MoneyUtil::ParseAmount("1.234.567", DecimalMark::Comma, m) && m == 123456700);
    CHECK(MoneyUtil::ParseAmount("1\xC2\xA0" "234,56", DecimalMark::Comma, m) && m == 123456);    // no-break space
    CHECK(MoneyUtil::ParseAmount("1\xE2\x80\xAF" "234,56", DecimalMark::Comma, m) && m == 123456); // narrow no-break space
    CHECK(MoneyUtil::ParseAmount("1'234.56", DecimalMark::Dot, m) && m == 123456);                 // Switzerland
    CHECK(MoneyUtil::ParseAmount("1,23,456.78", DecimalMark::Dot, m) && m == 12345678);            // India
    CHECK(MoneyUtil::ParseAmount("1,00,00,000", DecimalMark::Dot, m) && m == 1000000000);          // one crore
    CHECK(!MoneyUtil::ParseAmount("1,2345", DecimalMark::Dot, m));
    CHECK(!MoneyUtil::ParseAmount("12,,345", DecimalMark::Dot, m));
    CHECK(!MoneyUtil::ParseAmount(",123", DecimalMark::Dot, m));
    CHECK(!MoneyUtil::ParseAmount("1,234'567", DecimalMark::Dot, m));   // mixed grouping marks
    CHECK(!MoneyUtil::ParseAmount("1.234,56", DecimalMark::Dot, m));

    CHECK(MoneyUtil::DetectDecimalMark({"12,50", "3,40", "1.234,56"}, DecimalMark::Dot) == DecimalMark::Comma);
    CHECK(MoneyUtil::DetectDecimalMark({"12.50", "1,234.56", "7"}, DecimalMark::Comma) == DecimalMark::Dot);
    CHECK(MoneyUtil::DetectDecimalMark({"1.234.567"}, DecimalMark::Dot) == DecimalMark::Comma);
    // "1,500" and "250" do not tell: the fallback decides.
    CHECK(MoneyUtil::DetectDecimalMark({"1,500", "250"}, DecimalMark::Dot) == DecimalMark::Dot);
    CHECK(MoneyUtil::DetectDecimalMark({"1,500", "250"}, DecimalMark::Comma) == DecimalMark::Comma);
}

TEST_CASE("Money formatting uses currency symbols and grouping") {
    CHECK_EQ(MoneyUtil::Format(12345600, "INR"), std::string("\xE2\x82\xB9" "1,23,456.00"));
    CHECK_EQ(MoneyUtil::Format(123450, "USD"), std::string("$1,234.50"));
    CHECK_EQ(MoneyUtil::Format(-4500, "USD"), std::string("-$45.00"));
    CHECK_EQ(MoneyUtil::Format(100, "CHF"), std::string("CHF 1.00"));
}

TEST_CASE("Thirty 0.10 expenses exactly meet a 3.00 budget") {
    ExpenseTracker t;
    for (int i = 0; i < 30; i++) t.AddExpense(test::MakeExpense("Tea", 0.10, Date{2025, 6, 1}));
    t.SetOverallBudget(2025, 6, MoneyUtil::FromMajor(3.00));
    CHECK_EQ(t.GetMonthlyTotal(2025, 6), t.GetBudgetManager().GetOverallBudget(2025, 6));
}

TEST_CASE("Amount validation rejects NaN, infinity, negatives and huge values") {
    Money out;
    std::string err;
    CHECK(!Validation::ValidateAmount(std::numeric_limits<double>::quiet_NaN(), out, err));
    CHECK(!Validation::ValidateAmount(std::numeric_limits<double>::infinity(), out, err));
    CHECK(!Validation::ValidateAmount(-0.01, out, err));
    CHECK(!Validation::ValidateAmount(1e12, out, err));
    CHECK(Validation::ValidateAmount(19.999, out, err) && out == 2000);
}

TEST_CASE("Text normalization is UTF-8 safe") {
    std::string hindi = "\xE0\xA4\xA8\xE0\xA4\xAE\xE0\xA4\xB8\xE0\xA5\x8D\xE0\xA4\xA4\xE0\xA5\x87";   // नमस्ते
    CHECK_EQ(Validation::NormalizeText(hindi, 100), hindi);
    std::string cut = Validation::NormalizeText(hindi, 4);
    CHECK(Utils::IsValidUtf8(cut));
    CHECK_EQ(cut.size(), size_t(3));
    CHECK(Utils::IsValidUtf8(Validation::NormalizeText("bad\xFF\xFE bytes", 100)));
    CHECK_EQ(Validation::NormalizeText("  a\tb\n ", 100), std::string("a b"));
    CHECK_EQ(Validation::NormalizeText("one\r\ntwo\rthree", 100), std::string("one two three"));   // CRLF is one break
    std::string longText(1000, 'x');
    CHECK_EQ(Validation::NormalizeText(longText, Validation::kMaxDescriptionBytes), longText);
}

TEST_CASE("Currency and category normalization") {
    std::string c;
    CHECK(Validation::NormalizeCurrency(" usd ", c) && c == "USD");
    CHECK(!Validation::NormalizeCurrency("RUPEES", c));
    CHECK(!Validation::NormalizeCurrency("U1D", c));
    CHECK_EQ(Validation::NormalizeCategory("  Food   Court "), std::string("Food Court"));
    CHECK_EQ(Validation::NormalizeCategory("   "), std::string("General"));
}

TEST_CASE("Invalid expenses are rejected by the tracker") {
    ExpenseTracker t;
    CHECK(t.AddExpense(test::MakeExpense("", 5, Date{2025, 1, 1})) == 0);
    CHECK(t.AddExpense(test::MakeExpense("x", 5, Date{2025, 2, 30})) == 0);
    CHECK(t.AddExpense(test::MakeExpense("x", 5, Date{2025, 1, 1}, "Food", "RUPEES")) == 0);
    Expense neg = test::MakeExpense("x", 5, Date{2025, 1, 1});
    neg.SetAmount(-1);
    CHECK(t.AddExpense(neg) == 0);
    CHECK(t.GetExpenseCount() == 0);
    CHECK(!t.HasChanges());
}

TEST_CASE("Category variants collapse into one category") {
    ExpenseTracker t;
    t.AddExpense(test::MakeExpense("a", 1, Date{2025, 1, 1}, "Food"));
    t.AddExpense(test::MakeExpense("b", 2, Date{2025, 1, 2}, " food "));
    t.AddExpense(test::MakeExpense("c", 3, Date{2025, 1, 3}, "FOOD"));
    CHECK_EQ(t.GetCategories().size(), size_t(1));
    auto breakdown = t.GetCategoryBreakdown(2025, 1);
    CHECK_EQ(breakdown.size(), size_t(1));
    CHECK_EQ(breakdown["Food"], Money(600));
}

TEST_CASE("Filter criteria normalize inverted ranges") {
    FilterCriteria f;
    f.dateFrom = {2025, 5, 1};
    f.dateTo = {2025, 1, 1};
    f.amountMin = 500;
    f.amountMax = 100;
    CHECK(f.Normalize());
    CHECK(f.dateFrom == (Date{2025, 1, 1}));
    CHECK(f.amountMin == 100 && f.amountMax == 500);
    Expense e = test::MakeExpense("Lunch", 2, Date{2025, 3, 1}, "Food", "INR", TransactionType::Income);
    f.type = static_cast<int>(TransactionType::Expense);
    CHECK(!f.Matches(e));
    f.type = -1;
    CHECK(f.Matches(e));
}

TEST_CASE("The month picker steps across year ends and stops at the supported years") {
    int y = 2026, m = 12;
    Utils::StepMonth(y, m, +1, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == 2027 && m == 1);
    Utils::StepMonth(y, m, -1, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == 2026 && m == 12);
    Utils::StepMonth(y, m, -12, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == 2025 && m == 12);
    Utils::StepMonth(y, m, -25, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == 2023 && m == 11);

    // Month 0 = "whole year": the arrows move a year.
    y = 2026; m = 0;
    Utils::StepMonth(y, m, -1, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == 2025 && m == 0);

    // At the edges nothing moves (no year outside 1900..2100, no overflow).
    y = Validation::kMinYear; m = 1;
    Utils::StepMonth(y, m, -1, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == Validation::kMinYear && m == 1);
    y = Validation::kMaxYear; m = 12;
    Utils::StepMonth(y, m, +1, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == Validation::kMaxYear && m == 12);
    y = Validation::kMaxYear; m = 0;
    Utils::StepMonth(y, m, +1, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == Validation::kMaxYear && m == 0);
    y = 2026; m = 6;
    Utils::StepMonth(y, m, 2147483647, Validation::kMinYear, Validation::kMaxYear);
    CHECK(y == 2026 && m == 6);
}

TEST_CASE("Amounts typed in a form accept a decimal point or a decimal comma") {
    Money m = 0;
    CHECK(MoneyUtil::ParseTypedAmount("12.50", m) && m == MoneyUtil::FromMajor(12.50));
    CHECK(MoneyUtil::ParseTypedAmount("12,50", m) && m == MoneyUtil::FromMajor(12.50));
    CHECK(MoneyUtil::ParseTypedAmount("1,234.56", m) && m == MoneyUtil::FromMajor(1234.56));
    CHECK(MoneyUtil::ParseTypedAmount("1.234,56", m) && m == MoneyUtil::FromMajor(1234.56));
    CHECK(MoneyUtil::ParseTypedAmount("1 234,56", m) && m == MoneyUtil::FromMajor(1234.56));
    CHECK(MoneyUtil::ParseTypedAmount("1,23,456", m) && m == MoneyUtil::FromMajor(123456));
    CHECK(MoneyUtil::ParseTypedAmount("1250", m) && m == MoneyUtil::FromMajor(1250));
    // "1,234" is read the English way (one thousand two hundred thirty-four).
    CHECK(MoneyUtil::ParseTypedAmount("1,234", m) && m == MoneyUtil::FromMajor(1234));
    // Not amounts: refused, never guessed.
    CHECK(!MoneyUtil::ParseTypedAmount("", m));
    CHECK(!MoneyUtil::ParseTypedAmount("12..5", m));
    CHECK(!MoneyUtil::ParseTypedAmount("1.2.3,4", m));
    CHECK(!MoneyUtil::ParseTypedAmount("abc", m));
    CHECK(!MoneyUtil::ParseTypedAmount(",", m));
    CHECK(!MoneyUtil::ParseTypedAmount("1,2,3", m));
}

TEST_CASE("Filter periods cover whole months and years, across year ends and leap years") {
    Date from, to;
    CHECK(PresetRange(PeriodPreset::ThisMonth, Date{2024, 2, 10}, from, to));
    CHECK(from == (Date{2024, 2, 1}) && to == (Date{2024, 2, 29}));
    CHECK(PresetRange(PeriodPreset::ThisMonth, Date{2025, 2, 10}, from, to));
    CHECK(to == (Date{2025, 2, 28}));
    CHECK(PresetRange(PeriodPreset::LastMonth, Date{2026, 1, 15}, from, to));
    CHECK(from == (Date{2025, 12, 1}) && to == (Date{2025, 12, 31}));
    CHECK(PresetRange(PeriodPreset::LastMonth, Date{2026, 3, 31}, from, to));
    CHECK(from == (Date{2026, 2, 1}) && to == (Date{2026, 2, 28}));
    CHECK(PresetRange(PeriodPreset::ThisYear, Date{2026, 11, 30}, from, to));
    CHECK(from == (Date{2026, 1, 1}) && to == (Date{2026, 12, 31}));
    CHECK(PresetRange(PeriodPreset::LastYear, Date{2026, 1, 1}, from, to));
    CHECK(from == (Date{2025, 1, 1}) && to == (Date{2025, 12, 31}));
    // All time and custom dates don't touch the range.
    from = Date{2020, 5, 5};
    to = Date{2020, 6, 6};
    CHECK(!PresetRange(PeriodPreset::AllTime, Date{2026, 11, 30}, from, to));
    CHECK(!PresetRange(PeriodPreset::Custom, Date{2026, 11, 30}, from, to));
    CHECK(from == (Date{2020, 5, 5}) && to == (Date{2020, 6, 6}));
}
