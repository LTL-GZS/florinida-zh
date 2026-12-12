#include "zh.hpp"

#include <windows.h>

#include <string_view>
#include <unordered_map>

namespace {
struct Entry {
    const wchar_t* english;
    const wchar_t* chinese;
};
// Generated from i18n/zh-CN.json by scripts/zh-gen.py; keep the two in step.
const Entry kTable[] = {
#include "zh-table.inc"
};

bool readSwitch() {
    wchar_t value[8] = {};
    if (GetEnvironmentVariableW(L"FLORINIDA_ZH", value, 8) == 0) return true;
    const wchar_t c = value[0] == L' ' ? L'\0' : (value[0] >= L'A' && value[0] <= L'Z' ? value[0] + 32 : value[0]);
    return !(c == L'0' || c == L'f' || c == L'n' || c == L'o');
}

const std::unordered_map<std::wstring_view, const wchar_t*>& table() {
    static const std::unordered_map<std::wstring_view, const wchar_t*> map = [] {
        std::unordered_map<std::wstring_view, const wchar_t*> built;
        built.reserve(sizeof(kTable) / sizeof(kTable[0]));
        for (const Entry& entry : kTable) built.emplace(std::wstring_view(entry.english), entry.chinese);
        return built;
    }();
    return map;
}
}  // namespace

const wchar_t* zh::tr(const wchar_t* english) {
    if (!english || !*english) return english;
    if (!enabled()) return english;
    const auto& map = table();
    const auto it = map.find(std::wstring_view(english));
    return it == map.end() ? english : it->second;
}

bool zh::enabled() {
    static const bool on = readSwitch();
    return on;
}