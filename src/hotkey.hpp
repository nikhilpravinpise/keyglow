// The on/off shortcut, as written in the settings file: "Ctrl+Alt+L", "Ctrl+Shift+F9", or "none".
#pragma once
#include <windows.h>
#include <cwctype>
#include <string>

struct Hotkey {
    UINT modifiers = 0;  // MOD_ALT, MOD_CONTROL, MOD_SHIFT, MOD_WIN
    UINT key = 0;        // a virtual key, or 0 for no shortcut
};

// Anything that is not one key with at least one modifier gives no shortcut.
inline Hotkey parseHotkey(const std::wstring& text) {
    Hotkey result;
    std::wstring word;
    bool good = true;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i < text.size() && text[i] != L'+') {
            if (text[i] != L' ') word += static_cast<wchar_t>(towupper(text[i]));
            continue;
        }
        if (word == L"CTRL") result.modifiers |= MOD_CONTROL;
        else if (word == L"ALT") result.modifiers |= MOD_ALT;
        else if (word == L"SHIFT") result.modifiers |= MOD_SHIFT;
        else if (word == L"WIN") result.modifiers |= MOD_WIN;
        else if (word.size() == 1 && !result.key && (iswalpha(word[0]) || iswdigit(word[0]))) result.key = word[0];
        else if (word.size() > 1 && word.size() < 4 && word[0] == L'F' && !result.key) {
            const int n = _wtoi(word.c_str() + 1);
            if (n >= 1 && n <= 24) result.key = VK_F1 + n - 1;
            else good = false;
        } else good = false;
        word.clear();
    }
    return good && result.modifiers && result.key ? result : Hotkey{};
}

inline std::wstring hotkeyName(const Hotkey& h) {
    if (!h.key) return {};
    std::wstring name;
    if (h.modifiers & MOD_CONTROL) name += L"Ctrl+";
    if (h.modifiers & MOD_ALT) name += L"Alt+";
    if (h.modifiers & MOD_SHIFT) name += L"Shift+";
    if (h.modifiers & MOD_WIN) name += L"Win+";
    if (h.key >= VK_F1 && h.key <= VK_F24) return name + L"F" + std::to_wstring(h.key - VK_F1 + 1);
    return name + static_cast<wchar_t>(h.key);
}

// Windows treats AltGr as Ctrl+Alt, so on some layouts a Ctrl+Alt shortcut would swallow a letter
// (AltGr+L is one in Polish). True if any installed layout types a single letter of its own with it.
// Marks made of several code points, such as the Sanskrit ones on Indian English layouts, do not count:
// hardly anyone types them, and they would move the shortcut for everybody with that layout.
inline bool typesALetter(const Hotkey& h) {
    if (h.modifiers != (MOD_CONTROL | MOD_ALT) || !h.key) return false;
    HKL layouts[32];
    const int count = GetKeyboardLayoutList(32, layouts);
    BYTE state[256] = {};
    state[VK_CONTROL] = state[VK_MENU] = 0x80;
    for (int i = 0; i < count; ++i) {
        wchar_t typed[8];
        const UINT scan = MapVirtualKeyExW(h.key, MAPVK_VK_TO_VSC, layouts[i]);
        // Flag 4 leaves the keyboard's own state alone.
        const int n = ToUnicodeEx(h.key, scan, state, typed, 8, 4, layouts[i]);
        if (n == 1 && typed[0] >= 0x80) return true;
    }
    return false;
}
