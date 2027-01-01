// Is something else set to drive the keyboard? Kept separate so that it can be tested.
#pragma once
#include <windows.h>
#include <tlhelp32.h>
#include <cwchar>
#include <string>

inline bool dynamicLightingOn(const wchar_t* key = L"Software\\Microsoft\\Lighting") {
    DWORD value = 0, size = sizeof(value);
    const LSTATUS status =
        RegGetValueW(HKEY_CURRENT_USER, key, L"AmbientLightingEnabled", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status != ERROR_SUCCESS || value != 0;  // Windows treats a missing value as on
}

inline bool processRunning(const wchar_t* name) {
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W entry{};
    entry.dwSize = sizeof(entry);
    bool found = false;
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry))
        found = _wcsicmp(entry.szExeFile, name) == 0;
    CloseHandle(snapshot);
    return found;
}

// Empty when it is safe to write to the keyboard, otherwise what the user has to change.
inline std::wstring whyUnsafe() {
    if (dynamicLightingOn())
        return L"Turn off Dynamic Lighting first (Settings > Personalisation). "
               L"Two programs writing to this keyboard can crash Windows.";
    for (const wchar_t* other : {L"OpenRGB.exe", L"SignalRgb.exe"})
        if (processRunning(other))
            return std::wstring(L"Close ") + other +
                   L" first. Two programs writing to this keyboard at once can crash Windows.";
    return {};
}
