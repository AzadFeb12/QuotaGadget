#pragma once
#include "providers/ProviderCommon.h"
#ifdef _WIN32
#include <objbase.h>
#endif
#include <filesystem>
#include <stdexcept>

namespace qg::test {
namespace fs = std::filesystem;
inline void check(bool pass, const char* name) {
    if (!pass) throw std::runtime_error(name);
}
#ifdef _WIN32
struct Temporary {
    fs::path dir;
    Temporary() {
        GUID id{};
        wchar_t name[40]{};
        check(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, name, 40), "provider fixture id");
        dir = fs::temp_directory_path() / (std::wstring(L"quota-provider-") + name);
        check(fs::create_directory(dir), "provider fixture directory");
    }
    ~Temporary() {
        std::error_code ec;
        fs::remove_all(dir, ec);
    }
};
struct Variable {
    const wchar_t* key;
    std::wstring previous;
    Variable(const wchar_t* k, const fs::path& value) : key(k) {
        wchar_t old[32768]{};
        if (GetEnvironmentVariableW(key, old, static_cast<DWORD>(std::size(old)))) previous = old;
        check(SetEnvironmentVariableW(key, value.c_str()) != FALSE, "provider fixture environment");
    }
    ~Variable() { SetEnvironmentVariableW(key, previous.empty() ? nullptr : previous.c_str()); }
};
#endif
} // namespace qg::test
