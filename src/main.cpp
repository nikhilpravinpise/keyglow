// KeyGlow: the keyboard takes the colours of the screen. Off until you turn it on.
//
//   KeyGlow.exe [--on] [--mode auto|screen|sound|both] [--preview] [--log file] [--quit]
//
// With --preview only, to check how the window looks: [--capturable] [--contrast] [--dpi 96]
//
// A --preview copy never touches the keyboard. It shares nothing with the real app (its own instance,
// window, hotkey and settings), so it can be tested while the real one is running.
//
// This file is the window, the tray icon and what Windows tells us. Whether the lights should be on is
// decided in lifecycle.hpp; putting them there is the engine's job.
#include <windows.h>
#include <windowsx.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <wtsapi32.h>
#include <algorithm>
#include <cmath>
#include <objidl.h>
using std::max;  // GDI+ headers expect unqualified min and max
using std::min;
#include <gdiplus.h>
#include <memory>
#include <string>

#include "audio.hpp"
#include "capture.hpp"
#include "engine.hpp"
#include "hotkey.hpp"
#include "lamp.hpp"
#include "lifecycle.hpp"
#include "safety.hpp"
#include "settings.hpp"
#include "version.h"

namespace gp = Gdiplus;

namespace {

constexpr UINT kEngineMessage = WM_APP + 1, kTrayMessage = WM_APP + 2, kShowMessage = WM_APP + 3;
constexpr LRESULT kQuitting = 2;  // a copy's answer to kShowMessage while it is closing
constexpr int kHotkey = 1, kWidth = 440, kHeight = 424;
constexpr UINT_PTR kSettleTimer = 1, kQuitTimer = 2;
constexpr UINT kAfterSleep = 3000, kAfterDisplay = 2000, kQuitLimit = 8000;
enum MenuId { kMenuToggle = 100, kMenuMode, kMenuOpen = kMenuMode + kModeCount, kMenuQuit };
enum ControlId { kIdToggle = 200, kIdMode = 210, kIdRest = 220 };
constexpr int kRests = 3;

// GUID_CONSOLE_DISPLAY_STATE
constexpr GUID kDisplayState{0x6fe69556, 0x704a, 0x47a0, {0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47}};

struct Box {
    float x, y, w, h;
    gp::RectF rect() const { return {x, y, w, h}; }
};

// Layout in 96 dpi units.
constexpr Box kKeyboard{24, 84, 392, 92};
constexpr Box kToggle{24, 196, 392, 52};
constexpr Box kModes{24, 264, 392, 36};
constexpr Box kSwatchArea{150, 314, 266, 30};
constexpr Box kStatus{24, 352, 392, 36};
const wchar_t* const kModeNames[kModeCount] = {L"Auto", L"Screen", L"Sound", L"Both"};

const Rgb kRest[kRests] = {{212, 120, 0}, {255, 255, 255}, {0, 0, 0}};
const wchar_t* const kRestNames[kRests] = {L"Orange", L"White", L"Dark"};
const wchar_t* const kRestLabels[kRests] = {L"Leave keys orange when off", L"Leave keys white when off",
                                            L"Leave keys dark when off"};

struct App {
    HWND window = nullptr, toggle = nullptr, modes[kModeCount] = {}, rests[kRests] = {}, status = nullptr;
    HWND focus = nullptr;  // the control to give the focus back to
    std::unique_ptr<Engine> engine;
    Lifecycle life;
    Settings settings;
    Mode mode = Mode::Auto;
    int rest = 0;
    bool preview = false, capturable = false, quitting = false, asking = false, warned = false;
    bool markedActive = false, uncleanExit = false, restChanged = false, statusWarns = false, contrast = false;
    Hotkey hotkey;
    bool hotkeyOk = false;
    unsigned handledRun = 0;
    bool forceContrast = false;
    UINT forceDpi = 0;
    std::wstring problem, unsafe, tip;
    ULONGLONG unsafeChecked = 0, toggled = 0;
    UINT dpi = 96;
    float scale = 1;
    HFONT font = nullptr;
    HBRUSH brush = nullptr;
    HICON iconOn = nullptr, iconOff = nullptr;
    NOTIFYICONDATAW tray{};
    UINT taskbarCreated = 0;
} app;

Box segment(int i) { return {kModes.x + i * kModes.w / kModeCount, kModes.y, kModes.w / kModeCount, kModes.h}; }
Box swatch(int i) { return {kSwatchArea.x + i * 90.0f, kSwatchArea.y, 86, kSwatchArea.h}; }

// ------------------------------------------------------------------ colours and drawing
struct Palette {
    gp::Color background, panel, hover, chosen, chosenInk, ink, muted, accent, accentHover, accentInk, warn, edge;
};

gp::Color rgb(BYTE r, BYTE g, BYTE b) { return gp::Color(255, r, g, b); }
gp::Color system(int index) {
    const COLORREF c = GetSysColor(index);
    return rgb(GetRValue(c), GetGValue(c), GetBValue(c));
}
COLORREF gdi(const gp::Color& c) { return RGB(c.GetR(), c.GetG(), c.GetB()); }

bool highContrast() {
    if (app.preview && app.forceContrast) return true;
    HIGHCONTRASTW hc{sizeof(hc), 0, nullptr};
    return SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0) && (hc.dwFlags & HCF_HIGHCONTRASTON);
}

Palette palette() {
    if (app.contrast) {
        const gp::Color back = system(COLOR_WINDOW), ink = system(COLOR_WINDOWTEXT), mark = system(COLOR_HIGHLIGHT),
                        markInk = system(COLOR_HIGHLIGHTTEXT);
        return {back, back, back, mark, markInk, ink, ink, mark, mark, markInk, ink, ink};
    }
    return {rgb(18, 20, 25),   rgb(30, 33, 41),   rgb(40, 44, 54),    rgb(58, 66, 92),
            rgb(238, 240, 245), rgb(238, 240, 245), rgb(146, 152, 166), rgb(52, 98, 224),
            rgb(44, 86, 206),   rgb(255, 255, 255), rgb(255, 186, 92),  gp::Color(0, 0, 0, 0)};
}

gp::Color colour(Rgb c, BYTE alpha = 255) { return gp::Color(alpha, c.r, c.g, c.b); }

void roundedPath(gp::GraphicsPath& path, const Box& b, float r) {
    const float d = r * 2;
    path.AddArc(b.x, b.y, d, d, 180, 90);
    path.AddArc(b.x + b.w - d, b.y, d, d, 270, 90);
    path.AddArc(b.x + b.w - d, b.y + b.h - d, d, d, 0, 90);
    path.AddArc(b.x, b.y + b.h - d, d, d, 90, 90);
    path.CloseFigure();
}

void fill(gp::Graphics& g, const Box& b, float radius, const gp::Color& c) {
    gp::GraphicsPath path;
    roundedPath(path, b, radius);
    gp::SolidBrush brush(c);
    g.FillPath(&brush, &path);
}

void outline(gp::Graphics& g, const Box& b, float radius, const gp::Color& c, float width = 1) {
    gp::GraphicsPath path;
    roundedPath(path, b, radius);
    gp::Pen pen(c, width);
    g.DrawPath(&pen, &path);
}

// An outline that stays wholly inside `b`, for shapes that reach the edge of their control.
void edge(gp::Graphics& g, const Box& b, float radius, const gp::Color& c) {
    outline(g, {b.x + 0.5f, b.y + 0.5f, b.w - 1, b.h - 1}, radius, c);
}

void text(gp::Graphics& g, const std::wstring& s, const Box& b, float size, const gp::Color& c, bool bold = false,
          gp::StringAlignment align = gp::StringAlignmentNear,
          gp::StringAlignment vertical = gp::StringAlignmentCenter) {
    gp::FontFamily family(L"Segoe UI");
    gp::Font font(&family, size, bold ? gp::FontStyleBold : gp::FontStyleRegular, gp::UnitPixel);
    gp::StringFormat format;
    format.SetAlignment(align);
    format.SetLineAlignment(vertical);
    gp::SolidBrush brush(c);
    g.DrawString(s.c_str(), -1, &font, b.rect(), &format, &brush);
}

// Draws with `content` into memory and copies the result to `target`, so nothing flickers.
template <class Content>
void buffered(HDC target, int width, int height, Content content) {
    HDC memory = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, width, height);
    HGDIOBJ previous = SelectObject(memory, bitmap);
    {
        gp::Graphics g(memory);
        g.Clear(palette().background);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(gp::TextRenderingHintClearTypeGridFit);
        g.ScaleTransform(app.scale, app.scale);
        content(g);
    }
    BitBlt(target, 0, 0, width, height, memory, 0, 0, SRCCOPY);
    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
}

void drawKeyboard(gp::Graphics& g, const Snapshot& s) {
    const Palette p = palette();
    fill(g, kKeyboard, 14, p.panel);
    if (app.contrast) outline(g, kKeyboard, 14, p.edge);
    const float left = kKeyboard.x + 12, width = kKeyboard.w - 24;
    // The zones, sized the way the lamps divide the keyboard.
    const std::vector<float> x = s.zoneX.empty() ? std::vector<float>{0.12f, 0.25f, 0.54f, 0.93f} : s.zoneX;
    std::vector<size_t> order;
    for (size_t i = 0; i < x.size(); ++i) order.push_back(i);
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return x[a] < x[b]; });
    float from = 0;
    for (size_t n = 0; n < order.size(); ++n) {
        const size_t i = order[n];
        const float to = n + 1 < order.size() ? (x[i] + x[order[n + 1]]) / 2 : 1.0f;
        const Box zone{left + from * width + 2, kKeyboard.y + 12, (to - from) * width - 4, kKeyboard.h - 24};
        const bool lit = s.state != State::Off && i < s.zones.size() && s.zones[i] != Rgb{};
        if (lit) fill(g, Box{zone.x - 3, zone.y - 3, zone.w + 6, zone.h + 6}, 10, colour(s.zones[i], 60));
        fill(g, zone, 8, lit ? colour(s.zones[i]) : app.contrast ? p.background : rgb(45, 49, 60));
        if (app.contrast) outline(g, zone, 8, p.edge);
        // Key caps, so it reads as a keyboard.
        gp::SolidBrush gap(gp::Color(70, 10, 12, 16));
        for (float kx = zone.x + 16; kx < zone.x + zone.w - 6; kx += 18) g.FillRectangle(&gap, kx, zone.y, 2.0f, zone.h);
        for (float ky = zone.y + 17; ky < zone.y + zone.h - 6; ky += 17) g.FillRectangle(&gap, zone.x, ky, zone.w, 2.0f);
        from = to;
    }
}

std::wstring hintLine() {
    const std::wstring tray = L"Minimise to keep KeyGlow in the tray.";
    if (!app.hotkey.key) return tray;
    Hotkey shown = app.hotkey;
    if (app.preview && app.capturable) shown.modifiers &= ~MOD_SHIFT;  // screenshots show the app as it looks
    if (!app.hotkeyOk) return hotkeyName(shown) + L" is taken by another program. " + tray;
    return hotkeyName(shown) + L" turns it on or off anywhere. Minimise to keep it in the tray.";
}

// Everything that is not a control. The controls draw themselves.
void paint(HDC target) {
    RECT client;
    GetClientRect(app.window, &client);
    buffered(target, client.right, client.bottom, [](gp::Graphics& g) {
        const Palette p = palette();
        const Snapshot s = app.engine->snapshot();
        text(g, L"KeyGlow", {22, 16, 240, 36}, 26, p.ink, true);
        text(g, L"Your keyboard, in the colours of your screen and sound", {24, 52, 392, 20}, 13, p.muted);
        const Box badge{356, 28, 60, 24};
        const bool on = s.state == State::On;
        fill(g, badge, 12, app.contrast ? (on ? p.chosen : p.panel) : on ? rgb(28, 74, 52) : p.panel);
        if (app.contrast) outline(g, badge, 12, p.edge);
        text(g, on ? L"ON" : s.state == State::Off ? L"OFF" : L"...", badge, 12,
             app.contrast ? (on ? p.chosenInk : p.ink) : on ? rgb(110, 231, 160) : p.muted, true,
             gp::StringAlignmentCenter);
        drawKeyboard(g, s);
        text(g, L"When off, leave keys", {24, kSwatchArea.y, 124, kSwatchArea.h}, 12, p.muted);
        text(g, hintLine(), {24, 394, 396, 20}, 11, p.muted);
    });
}

void drawControl(const NMCUSTOMDRAW& draw) {
    const int id = static_cast<int>(draw.hdr.idFrom);
    const bool hot = (draw.uItemState & CDIS_HOT) != 0, pressed = (draw.uItemState & CDIS_SELECTED) != 0;
    const bool focused = (draw.uItemState & CDIS_FOCUS) &&
                         !(SendMessageW(draw.hdr.hwndFrom, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
    const Box box = id == kIdToggle ? kToggle : id < kIdRest ? segment(id - kIdMode) : swatch(id - kIdRest);
    buffered(draw.hdc, draw.rc.right - draw.rc.left, draw.rc.bottom - draw.rc.top, [&](gp::Graphics& g) {
        const Palette p = palette();
        g.TranslateTransform(-box.x, -box.y);
        Box shape = box;
        float radius = 8;
        if (id == kIdToggle) {
            const bool wanted = app.life.wanted();
            radius = 12;
            const gp::Color back = wanted ? (hot || pressed ? p.hover : p.panel) : (hot || pressed ? p.accentHover : p.accent);
            fill(g, box, radius, back);
            if (app.contrast) edge(g, box, radius, p.edge);
            const gp::Color ink = wanted ? p.ink : p.accentInk;
            const Box label{box.x, box.y + (pressed ? 1.0f : 0.0f), box.w, box.h};
            text(g, wanted ? L"Turn off" : L"Turn on", label, 17, app.contrast && wanted && hot ? p.ink : ink, true,
                 gp::StringAlignmentCenter);
        } else if (id < kIdRest) {
            const int i = id - kIdMode;
            const bool chosen = static_cast<int>(app.mode) == i;
            fill(g, kModes, 10, p.panel);
            if (app.contrast) edge(g, kModes, 10, p.edge);
            shape = {box.x + 3, box.y + 3, box.w - 6, box.h - 6};
            if (chosen) fill(g, shape, radius, p.chosen);
            else if (hot || pressed) fill(g, shape, radius, p.hover);
            text(g, kModeNames[i], box, 13, chosen ? p.chosenInk : p.muted, chosen, gp::StringAlignmentCenter);
        } else {
            const int i = id - kIdRest;
            const bool chosen = app.rest == i;
            fill(g, box, radius, chosen ? p.chosen : hot || pressed ? p.hover : p.panel);
            if (app.contrast) edge(g, box, radius, p.edge);
            fill(g, {box.x + 10, box.y + 10, 10, 10}, 5, i == 2 ? rgb(70, 74, 86) : colour(kRest[i]));
            if (app.contrast) outline(g, {box.x + 10, box.y + 10, 10, 10}, 5, chosen ? p.chosenInk : p.edge);
            text(g, kRestNames[i], {box.x + 26, box.y, box.w - 28, box.h}, 12, chosen ? p.chosenInk : p.muted);
        }
        if (focused)
            outline(g, {shape.x + 1.5f, shape.y + 1.5f, shape.w - 3, shape.h - 3}, radius - 1.5f,
                    id == kIdToggle && !app.life.wanted() ? p.accentInk : p.ink, 2);
    });
}

// ------------------------------------------------------------------ what the window says
const std::wstring& unsafeNow() {
    const ULONGLONG now = GetTickCount64();
    if (!app.preview && (!app.unsafeChecked || now - app.unsafeChecked >= 1000)) {
        app.unsafeChecked = now;
        app.unsafe = whyUnsafe();
    }
    return app.unsafe;
}

std::wstring statusLine(const Snapshot& s, bool& warns) {
    warns = false;
    if (s.state == State::Stopping) return L"Turning off...";
    if (s.state == State::Starting) return L"Starting...";
    if (s.state == State::Off) {
        if (app.life.wanted()) return L"Waking up. The lights come back in a moment.";
        warns = true;
        if (!app.problem.empty()) return app.problem;
        if (!unsafeNow().empty()) return unsafeNow();
        if (app.uncleanExit)
            return L"KeyGlow did not close properly last time. If the keys look stuck, turn it on and off once.";
        warns = false;
        if (app.preview) return L"Preview: the real keyboard is not touched.";
        if (app.restChanged) return L"The keys change to that the next time KeyGlow turns off.";
        return L"Ready. Your keyboard is left alone until you turn this on.";
    }
    warns = s.noScreen || s.noSound;
    if (s.noScreen)
        return s.usingBoth ? L"Cannot read the screen, so the colours come from the sound."
                           : L"Cannot read the screen. Trying again.";
    if (s.noSound) return L"No sound device to listen to. The keys glow softly until there is one.";
    std::wstring line = s.usingSound  ? L"Following the sound"
                        : s.usingBoth ? L"Screen colours, bouncing to the sound"
                                      : L"Following the screen";
    if (!s.usingSound && !s.usingBoth && s.delayMs > 0) line += L"  ·  about " + std::to_wstring(s.delayMs) + L" ms behind";
    if (app.preview && !app.capturable) line += L"  ·  preview only";  // screenshots show the app as it looks
    return line;
}

void setText(HWND control, const std::wstring& text) {
    wchar_t current[256] = {};
    GetWindowTextW(control, current, 256);
    if (text != current) SetWindowTextW(control, text.c_str());
}

// A radio group: one is checked, and only that one is reached with Tab.
void check(HWND* radios, int count, int chosen) {
    for (int i = 0; i < count; ++i) {
        const LONG_PTR style = GetWindowLongPtrW(radios[i], GWL_STYLE);
        const LONG_PTR wanted = i == chosen ? style | WS_TABSTOP : style & ~static_cast<LONG_PTR>(WS_TABSTOP);
        if (wanted != style) SetWindowLongPtrW(radios[i], GWL_STYLE, wanted);
        if ((SendMessageW(radios[i], BM_GETCHECK, 0, 0) == BST_CHECKED) != (i == chosen))
            SendMessageW(radios[i], BM_SETCHECK, i == chosen ? BST_CHECKED : BST_UNCHECKED, 0);
    }
}

void refresh() {
    if (!IsWindowVisible(app.window) || IsIconic(app.window)) return;
    setText(app.toggle, app.life.wanted() ? L"Turn off" : L"Turn on");
    check(app.modes, kModeCount, static_cast<int>(app.mode));
    check(app.rests, kRests, app.rest);
    bool warns = false;
    const std::wstring status = statusLine(app.engine->snapshot(), warns);
    app.statusWarns = warns;
    setText(app.status, status);
    InvalidateRect(app.window, nullptr, FALSE);
}

void redrawAll() {
    RedrawWindow(app.window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
    refresh();
}

// ------------------------------------------------------------------ tray
void updateTray() {
    const State state = app.engine->state();
    std::wstring tip = state == State::On         ? std::wstring(L"KeyGlow - on (") + kModeNames[static_cast<int>(app.mode)] + L")"
                       : state == State::Starting ? L"KeyGlow - starting"
                       : state == State::Stopping ? L"KeyGlow - turning off"
                       : app.problem.empty()      ? L"KeyGlow - off"
                                                  : L"KeyGlow - stopped: " + app.problem;
    const HICON icon = state == State::On ? app.iconOn : app.iconOff;
    if (tip == app.tip && icon == app.tray.hIcon) return;
    app.tip = tip;
    app.tray.hIcon = icon;
    wcsncpy(app.tray.szTip, tip.c_str(), ARRAYSIZE(app.tray.szTip) - 1);
    app.tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    if (!app.quitting) Shell_NotifyIconW(NIM_MODIFY, &app.tray);
}

void addTray() {
    app.tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP | NIF_SHOWTIP;
    Shell_NotifyIconW(NIM_ADD, &app.tray);
    app.tray.uVersion = NOTIFYICON_VERSION_4;
    Shell_NotifyIconW(NIM_SETVERSION, &app.tray);
    app.tip.clear();
    updateTray();
}

// Said once, and only when the window is not there to say it.
void balloon(const std::wstring& what) {
    if (app.quitting || (IsWindowVisible(app.window) && GetForegroundWindow() == app.window)) return;
    NOTIFYICONDATAW note = app.tray;
    note.uFlags = NIF_INFO;
    wcsncpy(note.szInfoTitle, L"KeyGlow turned off", ARRAYSIZE(note.szInfoTitle) - 1);
    wcsncpy(note.szInfo, what.c_str(), ARRAYSIZE(note.szInfo) - 1);
    note.dwInfoFlags = NIIF_WARNING | NIIF_NOSOUND | NIIF_RESPECT_QUIET_TIME;
    Shell_NotifyIconW(NIM_MODIFY, &note);
}

// ------------------------------------------------------------------ actions
// Remembered so that the next start can say the last one ended without tidying up.
void markActive() {
    const bool active = app.engine->state() != State::Off;
    if (active != app.markedActive) app.settings.set(L"active", app.markedActive = active);
}

// Deals with a run of the engine that ended by itself. Call before changing what is wanted.
void collect() {
    const Snapshot s = app.engine->snapshot();
    if (s.state == State::On && s.wrote) app.life.ran();
    if (s.state != State::Off || s.run == app.handledRun) return;
    app.handledRun = s.run;
    if (s.problem.empty()) return;
    if (app.life.failed(s.worthRetrying)) {
        SetTimer(app.window, kSettleTimer, kAfterSleep, nullptr);
        return;
    }
    app.problem = s.problem;
    balloon(s.problem);
}

// Makes the engine match what the lifecycle says.
void apply() {
    if (!app.quitting && app.life.shouldRun()) app.engine->start();
    else app.engine->requestStop(app.life.wanted() && !app.quitting);  // held back by Windows: go dark
    markActive();
    updateTray();
    refresh();
}

void turn(bool on) {
    collect();
    app.life.want(on);
    KillTimer(app.window, kSettleTimer);
    if (on) {
        app.problem.clear();
        app.uncleanExit = app.restChanged = false;
        app.handledRun = app.engine->snapshot().run;  // asked again: an ending run no longer matters
    }
    apply();
}

bool confirmFirstTime() {
    app.asking = true;
    const int answer = MessageBoxW(
        app.window,
        L"KeyGlow changes the colours of your keyboard quickly. Take care if you are sensitive to flashing light.\n\n"
        L"Do not use other keyboard lighting software at the same time: two programs writing to this keyboard "
        L"at once can crash Windows.",
        L"Before you turn KeyGlow on", MB_OKCANCEL | MB_ICONWARNING);
    app.asking = false;
    if (answer != IDOK) return false;
    app.warned = true;
    app.settings.set(L"warned", 1);
    return true;
}

// The user pressing the button, a key or the shortcut.
void toggle() {
    // A double click, or a key pressed twice by accident, is one request.
    if (app.asking || app.quitting || GetTickCount64() - app.toggled < GetDoubleClickTime()) return;
    collect();
    const bool on = !app.life.wanted();
    if (on && !app.warned && !confirmFirstTime()) return;
    app.toggled = GetTickCount64();
    turn(on);
}

// A radio button that receives the focus presses itself, so the focus only ever goes to the chosen one.
HWND focusFor(HWND control) {
    for (HWND mode : app.modes)
        if (control == mode) return app.modes[static_cast<int>(app.mode)];
    for (HWND rest : app.rests)
        if (control == rest) return app.rests[app.rest];
    return control;
}

void setMode(Mode mode) {
    app.mode = mode;
    app.engine->setMode(mode);
    app.settings.set(L"mode", static_cast<int>(mode));
    updateTray();
    redrawAll();
    const HWND focused = GetFocus();
    if (focused && focusFor(focused) != focused) SetFocus(focusFor(focused));  // a number key moved the choice
}

void setRest(int rest) {
    app.rest = rest;
    app.engine->setOffColour(kRest[rest]);
    app.settings.set(L"rest", rest);
    app.restChanged = app.engine->state() == State::Off;
    redrawAll();
}

void showWindow() {
    ShowWindow(app.window, SW_SHOW);
    ShowWindow(app.window, SW_RESTORE);
    SetForegroundWindow(app.window);
    app.unsafeChecked = 0;
    redrawAll();
}

// Leaves the screen at once; closes when the keyboard has been handed back.
void quit() {
    if (app.quitting) return;
    app.quitting = true;
    ShowWindow(app.window, SW_HIDE);
    Shell_NotifyIconW(NIM_DELETE, &app.tray);
    KillTimer(app.window, kSettleTimer);
    app.life.want(false);
    app.engine->requestStop();
    if (app.engine->state() == State::Off) DestroyWindow(app.window);
    else SetTimer(app.window, kQuitTimer, kQuitLimit, nullptr);
}

void trayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kMenuToggle, app.life.wanted() ? L"Turn off" : L"Turn on");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (int i = 0; i < kModeCount; ++i)
        AppendMenuW(menu, MF_STRING | (static_cast<int>(app.mode) == i ? MF_CHECKED : 0), kMenuMode + i, kModeNames[i]);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuOpen, L"Open KeyGlow");
    AppendMenuW(menu, MF_STRING, kMenuQuit, L"Quit");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, L"Version " TEXT(KEYGLOW_VERSION));
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(app.window);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, p.x, p.y, 0, app.window, nullptr);
    DestroyMenu(menu);
}

// ------------------------------------------------------------------ window
void place(HWND control, const Box& b) {
    const int left = static_cast<int>(std::lround(b.x * app.scale)), top = static_cast<int>(std::lround(b.y * app.scale));
    MoveWindow(control, left, top, static_cast<int>(std::lround((b.x + b.w) * app.scale)) - left,
               static_cast<int>(std::lround((b.y + b.h) * app.scale)) - top, TRUE);
}

// Sizes the window for its screen's scaling, smaller if the screen could not hold it otherwise.
void layout(const RECT* suggested) {
    MONITORINFO monitor{sizeof(monitor), {}, {}, 0};
    GetMonitorInfoW(suggested ? MonitorFromRect(suggested, MONITOR_DEFAULTTONEAREST)
                              : MonitorFromWindow(app.window, MONITOR_DEFAULTTONEAREST),
                    &monitor);
    const RECT& work = monitor.rcWork;
    RECT frame{};
    AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(GetWindowLongPtrW(app.window, GWL_STYLE)), FALSE, 0,
                             GetDpiForWindow(app.window));
    const int extraWidth = frame.right - frame.left, extraHeight = frame.bottom - frame.top;
    app.scale = min(app.dpi / 96.0f, min(static_cast<float>(work.right - work.left - extraWidth) / kWidth,
                                         static_cast<float>(work.bottom - work.top - extraHeight) / kHeight));
    const int width = static_cast<int>(std::lround(kWidth * app.scale)) + extraWidth;
    const int height = static_cast<int>(std::lround(kHeight * app.scale)) + extraHeight;
    RECT now{};
    GetWindowRect(app.window, &now);
    const int x = max<int>(work.left, min<int>(suggested ? suggested->left : now.left, work.right - width));
    const int y = max<int>(work.top, min<int>(suggested ? suggested->top : now.top, work.bottom - height));
    SetWindowPos(app.window, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);

    if (app.font) DeleteObject(app.font);
    app.font = CreateFontW(-static_cast<int>(std::lround(12 * app.scale)), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                           L"Segoe UI");
    SendMessageW(app.status, WM_SETFONT, reinterpret_cast<WPARAM>(app.font), TRUE);
    place(app.toggle, kToggle);
    for (int i = 0; i < kModeCount; ++i) place(app.modes[i], segment(i));
    for (int i = 0; i < kRests; ++i) place(app.rests[i], swatch(i));
    place(app.status, kStatus);
}

void createControls() {
    const auto make = [](const wchar_t* kind, const wchar_t* label, DWORD style, int id) {
        return CreateWindowExW(0, kind, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 0, 0, app.window,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
    };
    app.toggle = make(L"BUTTON", L"Turn on", BS_PUSHBUTTON | WS_TABSTOP | WS_GROUP, kIdToggle);
    for (int i = 0; i < kModeCount; ++i)
        app.modes[i] = make(L"BUTTON", kModeNames[i], BS_AUTORADIOBUTTON | BS_PUSHLIKE | (i ? 0 : WS_GROUP), kIdMode + i);
    for (int i = 0; i < kRests; ++i)
        app.rests[i] = make(L"BUTTON", kRestLabels[i], BS_AUTORADIOBUTTON | BS_PUSHLIKE | (i ? 0 : WS_GROUP), kIdRest + i);
    app.status = make(L"STATIC", L"", SS_LEFT | SS_NOPREFIX | WS_GROUP, 0);
}

void clicked(int id) {
    if (id == kIdToggle) toggle();
    else if (id >= kIdMode && id < kIdMode + kModeCount) setMode(static_cast<Mode>(id - kIdMode));
    else if (id >= kIdRest && id < kIdRest + kRests) setRest(id - kIdRest);
}

LRESULT onPower(HWND window, WPARAM wp, LPARAM lp) {
    collect();
    if (wp == PBT_APMSUSPEND) {
        app.engine->log("power: going to sleep");
        app.life.suspend();
        KillTimer(window, kSettleTimer);
        apply();
        app.engine->waitStopped(1500);  // Windows allows about two seconds
    } else if (wp == PBT_APMRESUMEAUTOMATIC || wp == PBT_APMRESUMESUSPEND) {
        if (app.life.resume()) {
            app.engine->log("power: awake again");
            SetTimer(window, kSettleTimer, kAfterSleep, nullptr);
        }
        apply();
    } else if (wp == PBT_POWERSETTINGCHANGE) {
        const auto* setting = reinterpret_cast<const POWERBROADCAST_SETTING*>(lp);
        if (IsEqualGUID(setting->PowerSetting, kDisplayState)) {
            const bool on = setting->Data[0] != 0;  // 0 off, 1 on, 2 dimmed
            if (on == app.life.displayOff()) app.engine->log(on ? "power: display on" : "power: display off");
            if (app.life.display(on)) SetTimer(window, kSettleTimer, kAfterDisplay, nullptr);
            apply();
        }
    }
    return TRUE;
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (app.taskbarCreated && message == app.taskbarCreated) {
        addTray();
        return 0;
    }
    switch (message) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC dc = BeginPaint(window, &ps);
            paint(dc);
            EndPaint(window, &ps);
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_NOTIFY: {
            const auto* header = reinterpret_cast<const NMHDR*>(lp);
            if (header->code != NM_CUSTOMDRAW) break;
            const auto* draw = reinterpret_cast<const NMCUSTOMDRAW*>(lp);
            if (draw->dwDrawStage != CDDS_PREPAINT) break;
            drawControl(*draw);
            return CDRF_SKIPDEFAULT;
        }
        case WM_CTLCOLORSTATIC: {
            const Palette p = palette();
            const HDC dc = reinterpret_cast<HDC>(wp);
            SetTextColor(dc, gdi(app.statusWarns ? p.warn : p.ink));
            SetBkColor(dc, gdi(p.background));
            if (app.brush) DeleteObject(app.brush);
            app.brush = CreateSolidBrush(gdi(p.background));
            return reinterpret_cast<LRESULT>(app.brush);
        }
        case WM_SETCURSOR:
            if (reinterpret_cast<HWND>(wp) != window && reinterpret_cast<HWND>(wp) != app.status) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_COMMAND:
            if (lp) {  // from a control
                if (HIWORD(wp) != BN_CLICKED) return 0;
                clicked(LOWORD(wp));
                // For the mouse, give the keys back to the window, so that Space means on and off again.
                if (SendMessageW(window, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS) SetFocus(window);
            } else if (LOWORD(wp) == kMenuToggle) {
                toggle();
            } else if (LOWORD(wp) >= kMenuMode && LOWORD(wp) < kMenuMode + kModeCount) {
                setMode(static_cast<Mode>(LOWORD(wp) - kMenuMode));
            } else if (LOWORD(wp) == kMenuOpen) {
                showWindow();
            } else if (LOWORD(wp) == kMenuQuit) {
                quit();
            }
            return 0;
        case WM_HOTKEY:
            toggle();
            return 0;
        case kEngineMessage:
            if (app.quitting) {
                if (app.engine->state() == State::Off) DestroyWindow(window);
                return 0;
            }
            collect();
            apply();
            return 0;
        case kShowMessage:
            if (app.quitting) return kQuitting;
            showWindow();
            return 1;
        case kTrayMessage:
            if (LOWORD(lp) == NIN_SELECT || LOWORD(lp) == NIN_KEYSELECT) showWindow();
            else if (LOWORD(lp) == WM_CONTEXTMENU) trayMenu();
            return 0;
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) ShowWindow(window, SW_HIDE);  // lives on in the tray
            else refresh();
            return 0;
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                if (IsChild(window, GetFocus())) app.focus = GetFocus();
                else app.focus = nullptr;
            } else if (!HIWORD(wp)) {
                app.unsafeChecked = 0;  // Dynamic Lighting may have been changed while we were away
                refresh();              // first, so that the chosen buttons are checked
                SetFocus(app.focus ? focusFor(app.focus) : window);
            }
            return 0;
        case WM_SETTINGCHANGE:
        case WM_SYSCOLORCHANGE:
        case WM_THEMECHANGED:
            app.contrast = highContrast();
            redrawAll();
            break;
        case WM_DPICHANGED:
            app.dpi = HIWORD(wp);
            layout(reinterpret_cast<const RECT*>(lp));
            redrawAll();
            return 0;
        case WM_POWERBROADCAST:
            return onPower(window, wp, lp);
        case WM_WTSSESSION_CHANGE:
            if (wp == WTS_CONSOLE_DISCONNECT || wp == WTS_CONSOLE_CONNECT) {
                collect();
                app.engine->log(wp == WTS_CONSOLE_CONNECT ? "session: back at this screen" : "session: someone else's screen");
                app.life.session(wp == WTS_CONSOLE_CONNECT);
                apply();
            }
            return 0;
        case WM_TIMER:
            if (wp == kQuitTimer) ExitProcess(0);  // the keyboard is not answering; do not linger
            KillTimer(window, kSettleTimer);
            collect();
            app.life.settled();
            apply();
            return 0;
        case WM_ENDSESSION:
            if (wp) {
                app.life.want(false);  // nothing may start it again while Windows finishes
                KillTimer(window, kSettleTimer);
                app.engine->requestStop();
                app.engine->waitStopped(4000);
                markActive();
            }
            return 0;
        case WM_CLOSE:
            quit();
            return 0;
        case WM_DESTROY:
            markActive();
            UnregisterHotKey(window, kHotkey);
            WTSUnRegisterSessionNotification(window);
            Shell_NotifyIconW(NIM_DELETE, &app.tray);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

// Keys that mean something wherever the focus is. A held key counts once.
bool handleKey(const MSG& m) {
    if (m.message != WM_KEYDOWN || (m.hwnd != app.window && !IsChild(app.window, m.hwnd))) return false;
    if (GetKeyState(VK_CONTROL) < 0 || GetKeyState(VK_MENU) < 0) return false;
    const bool repeat = (m.lParam & (1 << 30)) != 0;
    if (m.wParam == VK_SPACE) {
        if (repeat) return true;
        if (m.hwnd != app.window) return false;  // the focused button presses itself
        toggle();
    } else if (m.wParam == VK_RETURN) {
        if (repeat) return true;
        if (m.hwnd == app.window) toggle();
        else SendMessageW(m.hwnd, BM_CLICK, 0, 0);
    } else if (m.wParam >= '1' && m.wParam < '1' + kModeCount) {
        setMode(static_cast<Mode>(m.wParam - '1'));
    } else if (m.wParam == VK_ESCAPE) {
        ShowWindow(app.window, SW_MINIMIZE);
    } else {
        return false;
    }
    return true;
}

// ------------------------------------------------------------------ start-up
std::wstring folderOfExe() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s = path;
    return s.substr(0, s.find_last_of(L'\\') + 1);
}

std::wstring appDataFolder() {
    wchar_t path[MAX_PATH] = {};
    GetEnvironmentVariableW(L"LOCALAPPDATA", path, MAX_PATH);
    return std::wstring(path) + L"\\KeyGlow\\";
}

std::string windowsBuild() {
    char build[16] = "?";
    DWORD size = sizeof(build);
    RegGetValueA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion", "CurrentBuildNumber",
                 RRF_RT_REG_SZ, nullptr, build, &size);
    return build;
}

// The real keyboard, or in a preview a pretend one. Screen and sound are real either way.
EngineParts parts(bool preview) {
    EngineParts p;
    if (preview) {
        p.keyboard = [] { return std::make_unique<FakeKeyboard>(); };
        p.unsafe = [] { return std::wstring(); };
        p.lightingTakenOver = [] { return false; };
    } else {
        p.keyboard = [] { return std::make_unique<LampDevice>(); };
        p.unsafe = [] { return whyUnsafe(); };
        p.lightingTakenOver = [] { return dynamicLightingOn(); };
    }
    p.screen = [] { return std::make_unique<ScreenCapture>(); };
    p.audio = [] { return std::make_unique<AudioLoopback>(); };
    return p;
}

// One copy only: a second start shows the first one's window, or takes over from one that is closing.
// Returns false if there is nothing left for this process to do.
bool claimInstance(HANDLE single, const wchar_t* className, bool quitOther) {
    if (quitOther) {
        if (HWND other = FindWindowW(className, nullptr)) PostMessageW(other, WM_CLOSE, 0, 0);
        return false;
    }
    AllowSetForegroundWindow(ASFW_ANY);
    for (int waited = 0; waited < 10000; waited += 100) {
        if (HWND other = FindWindowW(className, nullptr)) {
            DWORD_PTR answer = 0;
            if (SendMessageTimeoutW(other, kShowMessage, 0, 0, SMTO_ABORTIFHUNG, 1000, &answer) &&
                answer != static_cast<DWORD_PTR>(kQuitting))
                return false;
        }
        const DWORD got = WaitForSingleObject(single, 100);
        if (got == WAIT_OBJECT_0 || got == WAIT_ABANDONED) return true;
    }
    return false;
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    bool turnOn = false, quitOther = false, modeGiven = false;
    EngineOptions options;

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--on") turnOn = true;
        else if (a == L"--quit") quitOther = true;
        else if (a == L"--preview") app.preview = true;
        else if (a == L"--blank") options.blank = true;
        else if (a == L"--capturable") app.capturable = true;  // for test screenshots
        else if (a == L"--contrast") app.forceContrast = true;
        else if (a == L"--dpi" && i + 1 < argc) app.forceDpi = _wtoi(argv[++i]);
        else if (a == L"--log" && i + 1 < argc) options.logPath = argv[++i], options.everyFrame = true;
        else if (a == L"--mode" && i + 1 < argc) {
            const std::wstring m = argv[++i];
            modeGiven = true;
            app.mode = m == L"screen"  ? Mode::Screen
                       : m == L"sound" ? Mode::Sound
                       : m == L"both"  ? Mode::Both
                                       : Mode::Auto;
        }
    }
    LocalFree(argv);

    const wchar_t* const className = app.preview ? L"KeyGlow.Preview.Window" : L"KeyGlow.Window";
    HANDLE single = CreateMutexW(nullptr, TRUE, app.preview ? L"Local\\KeyGlow.Preview" : L"Local\\KeyGlow.App");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (!claimInstance(single, className, quitOther)) return 0;
    } else if (quitOther) {
        return 0;
    }

    const std::wstring base = app.preview ? L"keyglow-preview" : L"keyglow";
    const std::wstring folder = writableFolder(folderOfExe(), appDataFolder(), base + L".ini");
    app.settings = Settings(folder + base + L".ini");
    const int savedMode = app.settings.get(L"mode", -1, kModeCount);
    if (!modeGiven && savedMode >= 0) app.mode = static_cast<Mode>(savedMode);
    app.rest = app.settings.get(L"rest", 0, kRests);
    app.uncleanExit = app.settings.get(L"active", 0, 2) == 1;
    // Settings saved by a version without the warning mean KeyGlow has been used before. From now on that
    // is written down at the first start, so that changing a setting does not count as having been warned.
    const int warned = app.settings.get(L"warned", -1, 2);
    app.warned = app.preview || warned == 1 || (warned < 0 && savedMode >= 0);
    if (!app.preview && warned < 0) app.settings.set(L"warned", app.warned);
    if (app.uncleanExit) app.settings.set(L"active", 0);
    if (options.logPath.empty()) {
        options.logPath = folder + base + L".log";
        WIN32_FILE_ATTRIBUTE_DATA info{};
        if (GetFileAttributesExW(options.logPath.c_str(), GetFileExInfoStandard, &info) && info.nFileSizeLow > 1000000)
            DeleteFileW(options.logPath.c_str());
    }

    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    gp::GdiplusStartupInput startup;
    ULONG_PTR token = 0;
    gp::GdiplusStartup(&token, &startup, nullptr);

    const auto smallIcon = [&](int id) {
        return static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(id), IMAGE_ICON, GetSystemMetrics(SM_CXSMICON),
                                             GetSystemMetrics(SM_CYSMICON), 0));
    };
    app.iconOn = smallIcon(1);
    app.iconOff = smallIcon(2);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hIconSm = app.iconOn;
    RegisterClassExW(&wc);
    app.window = CreateWindowExW(0, className, L"KeyGlow",
                                 WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN,
                                 CW_USEDEFAULT, CW_USEDEFAULT, kWidth, kHeight, nullptr, nullptr, instance, nullptr);
    app.contrast = highContrast();
    if (!app.contrast) {
        const BOOL dark = TRUE;
        DwmSetWindowAttribute(app.window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
        const COLORREF caption = RGB(18, 20, 25);
        DwmSetWindowAttribute(app.window, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));
    }

    // Keep our own window out of the capture, or the colours it shows would feed back into the keys.
    if (!(app.capturable && app.preview)) SetWindowDisplayAffinity(app.window, 0x11 /* WDA_EXCLUDEFROMCAPTURE */);

    app.engine = std::make_unique<Engine>(app.window, kEngineMessage, parts(app.preview), options);
    app.engine->setMode(app.mode);
    app.engine->setOffColour(kRest[app.rest]);
    app.engine->log(std::string("KeyGlow " KEYGLOW_VERSION " on Windows build ") + windowsBuild() +
                    (app.preview ? ", preview: the keyboard is not touched" : ""));

    // Ctrl+Alt+L unless the settings say otherwise, or a keyboard layout needs it to type a letter.
    const std::wstring chosen = app.settings.text(L"hotkey");
    app.hotkey = parseHotkey(chosen.empty() ? L"Ctrl+Alt+L" : chosen);
    if (chosen.empty() && typesALetter(app.hotkey)) app.hotkey = parseHotkey(L"Ctrl+Alt+F10");
    if (app.preview && app.hotkey.key) app.hotkey.modifiers |= MOD_SHIFT;
    app.hotkeyOk = app.hotkey.key &&
                   RegisterHotKey(app.window, kHotkey, app.hotkey.modifiers | MOD_NOREPEAT, app.hotkey.key) != FALSE;

    app.tray.cbSize = sizeof(app.tray);
    app.tray.hWnd = app.window;
    app.tray.uID = 1;
    app.tray.uCallbackMessage = kTrayMessage;
    app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    createControls();
    app.dpi = app.preview && app.forceDpi ? app.forceDpi : GetDpiForWindow(app.window);
    layout(nullptr);
    addTray();

    WTSRegisterSessionNotification(app.window, NOTIFY_FOR_THIS_SESSION);
    RegisterSuspendResumeNotification(app.window, DEVICE_NOTIFY_WINDOW_HANDLE);
    RegisterPowerSettingNotification(app.window, &kDisplayState, DEVICE_NOTIFY_WINDOW_HANDLE);

    ShowWindow(app.window, show);
    SetFocus(app.window);
    redrawAll();
    if (turnOn) turn(true);

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        if (handleKey(message) || IsDialogMessageW(app.window, &message)) continue;
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    app.engine.reset();
    gp::GdiplusShutdown(token);
    CloseHandle(single);
    return 0;
}
