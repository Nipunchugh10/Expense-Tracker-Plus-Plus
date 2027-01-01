#include "FilterCriteria.h"
#include "Utils.h"
#include <utility>

bool PresetRange(PeriodPreset preset, const Date& today, Date& from, Date& to) {
    switch (preset) {
        case PeriodPreset::ThisMonth:
            from = {today.year, today.month, 1};
            to = Utils::EndOfMonth(today.year, today.month);
            return true;
        case PeriodPreset::LastMonth: {
            int y = today.month == 1 ? today.year - 1 : today.year;
            int m = today.month == 1 ? 12 : today.month - 1;
            from = {y, m, 1};
            to = Utils::EndOfMonth(y, m);
            return true;
        }
        case PeriodPreset::ThisYear:
            from = {today.year, 1, 1};
            to = {today.year, 12, 31};
            return true;
        case PeriodPreset::LastYear:
            from = {today.year - 1, 1, 1};
            to = {today.year - 1, 12, 31};
            return true;
        case PeriodPreset::AllTime:
        case PeriodPreset::Custom:
            break;
    }
    return false;
}

bool FilterCriteria::Matches(const Expense& e) const {
    if (!searchText.empty() &&
        !Utils::ContainsCI(e.GetDescription(), searchText) &&
        !Utils::ContainsCI(e.GetCategory(), searchText)) {
        return false;
    }
    if (e.GetDate() < dateFrom || e.GetDate() > dateTo) return false;
    if (!category.empty() && !Utils::EqualsCI(e.GetCategory(), category)) return false;
    if (!currency.empty() && !Utils::EqualsCI(e.GetCurrency(), currency)) return false;
    if (e.GetAmount() < amountMin || e.GetAmount() > amountMax) return false;
    if (type >= 0 && static_cast<int>(e.GetType()) != type) return false;
    return true;
}

bool FilterCriteria::operator==(const FilterCriteria& o) const {
    return searchText == o.searchText && dateFrom == o.dateFrom && dateTo == o.dateTo && category == o.category &&
           currency == o.currency && amountMin == o.amountMin && amountMax == o.amountMax && type == o.type;
}

void FilterCriteria::Reset() {
    *this = FilterCriteria();
}

bool FilterCriteria::Normalize() {
    bool swapped = false;
    if (dateTo < dateFrom) { std::swap(dateFrom, dateTo); swapped = true; }
    if (amountMax < amountMin) { std::swap(amountMin, amountMax); swapped = true; }
    return swapped;
}
