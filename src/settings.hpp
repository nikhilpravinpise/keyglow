// A few settings in an ini file: next to the exe, so the app stays portable, or in the user's own
// AppData when that folder cannot be written (Program Files, a read-only share).
#pragma once
#include <windows.h>
#include <string>

// The folder (ending in a backslash) to keep `file` in.
inline std::wstring writableFolder(const std::wstring& preferred, const std::wstring& fallback,
                                   const std::wstring& file) {
    const HANDLE h = CreateFileW((preferred + file).c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        CloseHandle(h);
        return preferred;
    }
    CreateDirectoryW(fallback.c_str(), nullptr);
    return fallback;
}

class Settings {
public:
    Settings() = default;
    explicit Settings(std::wstring path) : path_(std::move(path)) {}

    // A missing or nonsensical value reads as `otherwise`.
    int get(const wchar_t* name, int otherwise, int count) const {
        const int value = GetPrivateProfileIntW(L"keyglow", name, otherwise, path_.c_str());
        return value >= 0 && value < count ? value : otherwise;
    }
    std::wstring text(const wchar_t* name) const {
        wchar_t value[64] = {};
        GetPrivateProfileStringW(L"keyglow", name, L"", value, 64, path_.c_str());
        return value;
    }
    void set(const wchar_t* name, int value) const {
        WritePrivateProfileStringW(L"keyglow", name, std::to_wstring(value).c_str(), path_.c_str());
    }

private:
    std::wstring path_;
};
