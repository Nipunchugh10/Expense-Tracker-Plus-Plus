#include "Migration.h"
#include <algorithm>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace Migration {

namespace {
bool StartsWith(const std::string& s, const std::string& p) { return s.compare(0, p.size(), p) == 0; }
bool EndsWith(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(s.size() - p.size(), p.size(), p) == 0;
}

bool IsPlainDataName(const std::string& name) {
    static const char* const kExact[] = {"expenses.json", "expenses.json.bak", "expenses.json.tmp",
                                         "category_rules.json", "category_rules.json.bak", "category_rules.json.tmp"};
    for (const char* e : kExact) {
        if (name == e) return true;
    }
    // expenses.v1.bak.json, expenses.before-reset-YYYYMMDD-HHMMSS.json, expenses.corrupt-....json, ...
    return StartsWith(name, "expenses.") && EndsWith(name, ".json") && name.find('/') == std::string::npos &&
           name.find('\\') == std::string::npos;
}
} // namespace

std::vector<fs::path> PlainDataFiles(const fs::path& dir) {
    std::vector<fs::path> out;
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        if (!it->is_regular_file(ec) || it->is_symlink(ec)) continue;
        if (IsPlainDataName(it->path().filename().string())) out.push_back(it->path());
    }
    return out;
}

bool ShredFile(const fs::path& file) {
    std::error_code ec;
    const auto size = fs::file_size(file, ec);
    if (!ec && size > 0) {
        std::fstream f(file, std::ios::in | std::ios::out | std::ios::binary);
        if (f) {
            std::vector<char> zeros(64 * 1024, 0);
            std::uintmax_t left = size;
            while (left > 0 && f) {
                std::size_t chunk = static_cast<std::size_t>(std::min<std::uintmax_t>(left, zeros.size()));
                f.write(zeros.data(), static_cast<std::streamsize>(chunk));
                left -= chunk;
            }
            f.flush();
        }
    }
    fs::remove(file, ec);
    return !ec && !fs::exists(file, ec);
}

std::vector<fs::path> RemovePlainData(const fs::path& dir) {
    std::vector<fs::path> failed;
    for (const fs::path& f : PlainDataFiles(dir)) {
        if (!ShredFile(f)) failed.push_back(f);
    }
    return failed;
}

} // namespace Migration
