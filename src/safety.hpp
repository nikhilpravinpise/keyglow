// Is something else set to drive the keyboard? Kept separate so that it can be tested.
#pragma once
#include <windows.h>

inline bool dynamicLightingOn(const wchar_t* key = L"Software\\Microsoft\\Lighting") {
    DWORD value = 0, size = sizeof(value);
    const LSTATUS status =
        RegGetValueW(HKEY_CURRENT_USER, key, L"AmbientLightingEnabled", RRF_RT_REG_DWORD, nullptr, &value, &size);
    return status != ERROR_SUCCESS || value != 0;  // Windows treats a missing value as on
}
