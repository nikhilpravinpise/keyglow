// KeyGlow: the keyboard takes the colours of the screen. Off until you turn it on.
//
//   KeyGlow.exe [--on] [--mode auto|screen|sound|both] [--preview] [--log file] [--quit]
//
// A --preview copy never touches the keyboard. It shares nothing with the real app (its own instance,
// window, hotkey and settings), so it can be tested while the real one is running.
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <algorithm>
#include <objidl.h>
using std::max;  // GDI+ headers expect unqualified min and max
using std::min;
#include <gdiplus.h>
#include <memory>
#include <string>

#include "engine.hpp"

namespace gp = Gdiplus;

namespace {

constexpr UINT kEngineMessage = WM_APP + 1, kTrayMessage = WM_APP + 2, kShowMessage = WM_APP + 3;
constexpr int kHotkey = 1, kWidth = 440, kHeight = 424;
enum MenuId { kMenuToggle = 100, kMenuAuto, kMenuScreen, kMenuSound, kMenuBoth, kMenuOpen, kMenuQuit };

struct Box {
    float x, y, w, h;
    bool has(float px, float py) const { return px >= x && px < x + w && py >= y && py < y + h; }
    gp::RectF rect() const { return {x, y, w, h}; }
};

// Layout in 96 dpi units.
constexpr Box kKeyboard{24, 84, 392, 92};
constexpr Box kToggle{24, 196, 392, 52};
constexpr Box kModes{24, 264, 392, 36};
constexpr Box kSwatchArea{150, 314, 266, 30};
enum Hit { kNone = -1, kHitToggle, kHitAuto, kHitScreen, kHitSound, kHitBoth, kHitOrange, kHitWhite, kHitDark };
const wchar_t* const kModeNames[kModeCount] = {L"Auto", L"Screen", L"Sound", L"Both"};

const Rgb kRest[3] = {{212, 120, 0}, {255, 255, 255}, {0, 0, 0}};
const wchar_t* const kRestNames[3] = {L"Orange", L"White", L"Off"};

struct App {
    HWND window = nullptr;
    std::unique_ptr<Engine> engine;
    Mode mode = Mode::Auto;
    int rest = 0;
    bool preview = false, capturable = false, hotkeyOk = false, resume = false, tracking = false;
    int hover = kNone;
    UINT dpi = 96;
    NOTIFYICONDATAW tray{};
    UINT taskbarCreated = 0;
    std::wstring settings;
} app;

Box segment(int i) { return {kModes.x + i * kModes.w / kModeCount, kModes.y, kModes.w / kModeCount, kModes.h}; }
Box swatch(int i) { return {kSwatchArea.x + i * 90.0f, kSwatchArea.y, 86, kSwatchArea.h}; }

int hitTest(float x, float y) {
    if (kToggle.has(x, y)) return kHitToggle;
    for (int i = 0; i < kModeCount; ++i)
        if (segment(i).has(x, y)) return kHitAuto + i;
    for (int i = 0; i < 3; ++i)
        if (swatch(i).has(x, y)) return kHitOrange + i;
    return kNone;
}

// ------------------------------------------------------------------ drawing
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

const gp::Color kBackground(255, 18, 20, 25), kPanel(255, 30, 33, 41), kPanelHover(255, 40, 44, 54),
    kInk(255, 238, 240, 245), kMuted(255, 146, 152, 166), kAccent(255, 88, 130, 255), kAccentHover(255, 112, 150, 255),
    kWarn(255, 255, 186, 92);

void drawKeyboard(gp::Graphics& g, const Snapshot& s) {
    fill(g, kKeyboard, 14, kPanel);
    const float left = kKeyboard.x + 12, width = kKeyboard.w - 24;
    // The zones, sized the way the lamps divide the keyboard.
    std::vector<float> x = s.lampX.size() == 4 ? s.lampX : std::vector<float>{0.12f, 0.25f, 0.54f, 0.93f};
    float from = 0;
    for (size_t i = 0; i < x.size(); ++i) {
        const float to = i + 1 < x.size() ? (x[i] + x[i + 1]) / 2 : 1.0f;
        const Box zone{left + from * width + 2, kKeyboard.y + 12, (to - from) * width - 4, kKeyboard.h - 24};
        const bool lit = s.running && i < s.zones.size() && s.zones[i] != Rgb{};
        if (lit) fill(g, Box{zone.x - 3, zone.y - 3, zone.w + 6, zone.h + 6}, 10, colour(s.zones[i], 60));
        fill(g, zone, 8, lit ? colour(s.zones[i]) : gp::Color(255, 45, 49, 60));
        // Key caps, so it reads as a keyboard.
        gp::SolidBrush gap(gp::Color(70, 10, 12, 16));
        for (float kx = zone.x + 16; kx < zone.x + zone.w - 6; kx += 18) g.FillRectangle(&gap, kx, zone.y, 2.0f, zone.h);
        for (float ky = zone.y + 17; ky < zone.y + zone.h - 6; ky += 17) g.FillRectangle(&gap, zone.x, ky, zone.w, 2.0f);
        from = to;
    }
}

std::wstring statusLine(const Snapshot& s) {
    if (!s.problem.empty()) return s.problem;
    if (!s.running) {
        if (app.preview) return L"Preview: the real keyboard is not touched.";
        const std::wstring unsafe = whyUnsafe();
        return unsafe.empty() ? L"Ready. Your keyboard is left alone until you turn this on." : unsafe;
    }
    std::wstring line = s.usingSound  ? L"Following the sound"
                        : s.usingBoth ? L"Screen colours, bouncing to the sound"
                                      : L"Following the screen";
    if (!s.usingSound && !s.usingBoth && s.delayMs > 0) line += L"  ·  about " + std::to_wstring(s.delayMs) + L" ms behind";
    if (app.preview && !app.capturable) line += L"  ·  preview only";  // screenshots show the app as it looks
    return line;
}

void paint(HDC target) {
    RECT client;
    GetClientRect(app.window, &client);
    HDC memory = CreateCompatibleDC(target);
    HBITMAP bitmap = CreateCompatibleBitmap(target, client.right, client.bottom);
    HGDIOBJ previous = SelectObject(memory, bitmap);
    {
        gp::Graphics g(memory);
        g.Clear(kBackground);
        g.SetSmoothingMode(gp::SmoothingModeAntiAlias);
        g.SetTextRenderingHint(gp::TextRenderingHintClearTypeGridFit);
        const float scale = app.dpi / 96.0f;
        g.ScaleTransform(scale, scale);

        const Snapshot s = app.engine->snapshot();
        text(g, L"KeyGlow", {22, 16, 240, 36}, 26, kInk, true);
        text(g, L"Your keyboard, the colour of your screen", {24, 52, 330, 20}, 13, kMuted);
        const Box badge{356, 28, 60, 24};
        fill(g, badge, 12, s.running ? gp::Color(255, 28, 74, 52) : kPanel);
        text(g, s.running ? L"ON" : L"OFF", badge, 12, s.running ? gp::Color(255, 110, 231, 160) : kMuted, true,
             gp::StringAlignmentCenter);
        drawKeyboard(g, s);

        const bool over = app.hover == kHitToggle;
        fill(g, kToggle, 12, s.running ? (over ? kPanelHover : kPanel) : (over ? kAccentHover : kAccent));
        text(g, s.running ? L"Turn off" : L"Turn on", kToggle, 17, kInk, true, gp::StringAlignmentCenter);

        fill(g, kModes, 10, kPanel);
        for (int i = 0; i < kModeCount; ++i) {
            const Box b = segment(i), inner{b.x + 3, b.y + 3, b.w - 6, b.h - 6};
            const bool chosen = static_cast<int>(app.mode) == i;
            if (chosen) fill(g, inner, 8, gp::Color(255, 58, 66, 92));
            else if (app.hover == kHitAuto + i) fill(g, inner, 8, kPanelHover);
            text(g, kModeNames[i], b, 13, chosen ? kInk : kMuted, chosen, gp::StringAlignmentCenter);
        }

        text(g, L"When off, leave keys", {24, kSwatchArea.y, 124, kSwatchArea.h}, 12, kMuted);
        for (int i = 0; i < 3; ++i) {
            const Box b = swatch(i);
            fill(g, b, 8, app.rest == i ? gp::Color(255, 58, 66, 92) : app.hover == kHitOrange + i ? kPanelHover : kPanel);
            fill(g, {b.x + 10, b.y + 10, 10, 10}, 5, i == 2 ? gp::Color(255, 70, 74, 86) : colour(kRest[i]));
            text(g, kRestNames[i], {b.x + 26, b.y, b.w - 28, b.h}, 12, app.rest == i ? kInk : kMuted);
        }

        const bool warning = !s.problem.empty() || (!s.running && !app.preview && !whyUnsafe().empty());
        text(g, statusLine(s), {24, 352, 392, 36}, 12, warning ? kWarn : kInk, false, gp::StringAlignmentNear,
             gp::StringAlignmentNear);
        text(g, app.hotkeyOk ? L"Ctrl+Alt+L turns it on or off anywhere. Minimise to keep it in the tray."
                             : L"Ctrl+Alt+L is taken by another program. Minimise to keep KeyGlow in the tray.",
             {24, 394, 396, 20}, 11, kMuted);
    }
    BitBlt(target, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
    SelectObject(memory, previous);
    DeleteObject(bitmap);
    DeleteDC(memory);
}

// ------------------------------------------------------------------ actions
void redraw() { InvalidateRect(app.window, nullptr, FALSE); }

void updateTray() {
    const bool on = app.engine->running();
    wcsncpy(app.tray.szTip, on ? L"KeyGlow - on" : L"KeyGlow - off", ARRAYSIZE(app.tray.szTip) - 1);
    app.tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &app.tray);
}

void addTray() {
    app.tray.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    Shell_NotifyIconW(NIM_ADD, &app.tray);
    updateTray();
}

void toggle() {
    if (app.engine->running()) app.engine->stop();
    else app.engine->start();
    updateTray();
    redraw();
}

void save() {
    WritePrivateProfileStringW(L"keyglow", L"mode", std::to_wstring(static_cast<int>(app.mode)).c_str(),
                               app.settings.c_str());
    WritePrivateProfileStringW(L"keyglow", L"rest", std::to_wstring(app.rest).c_str(), app.settings.c_str());
}

void setMode(Mode mode) {
    app.mode = mode;
    app.engine->setMode(mode);
    save();
    redraw();
}

void setRest(int rest) {
    app.rest = rest;
    app.engine->setOffColour(kRest[rest]);
    save();
    redraw();
}

void act(int hit) {
    if (hit == kHitToggle) toggle();
    else if (hit >= kHitAuto && hit <= kHitBoth) setMode(static_cast<Mode>(hit - kHitAuto));
    else if (hit >= kHitOrange && hit <= kHitDark) setRest(hit - kHitOrange);
}

void showWindow() {
    ShowWindow(app.window, SW_SHOW);
    ShowWindow(app.window, SW_RESTORE);
    SetForegroundWindow(app.window);
}

void trayMenu() {
    HMENU menu = CreatePopupMenu();
    AppendMenuW(menu, MF_STRING, kMenuToggle, app.engine->running() ? L"Turn off" : L"Turn on");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    for (int i = 0; i < kModeCount; ++i)
        AppendMenuW(menu, MF_STRING | (static_cast<int>(app.mode) == i ? MF_CHECKED : 0), kMenuAuto + i, kModeNames[i]);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kMenuOpen, L"Open KeyGlow");
    AppendMenuW(menu, MF_STRING, kMenuQuit, L"Quit");
    POINT p;
    GetCursorPos(&p);
    SetForegroundWindow(app.window);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON, p.x, p.y, 0, app.window, nullptr);
    DestroyMenu(menu);
}

void fitToDpi(const RECT* suggested) {
    RECT r{0, 0, MulDiv(kWidth, app.dpi, 96), MulDiv(kHeight, app.dpi, 96)};
    AdjustWindowRectExForDpi(&r, static_cast<DWORD>(GetWindowLongPtrW(app.window, GWL_STYLE)), FALSE, 0, app.dpi);
    SetWindowPos(app.window, nullptr, suggested ? suggested->left : 0, suggested ? suggested->top : 0,
                 r.right - r.left, r.bottom - r.top, SWP_NOZORDER | SWP_NOACTIVATE | (suggested ? 0 : SWP_NOMOVE));
}

LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (app.taskbarCreated && message == app.taskbarCreated) {
        addTray();
        return 0;
    }
    const float scale = app.dpi / 96.0f;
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
        case WM_MOUSEMOVE: {
            const int hit = hitTest(GET_X_LPARAM(lp) / scale, GET_Y_LPARAM(lp) / scale);
            if (hit != app.hover) {
                app.hover = hit;
                redraw();
            }
            if (!app.tracking) {
                TRACKMOUSEEVENT t{sizeof(t), TME_LEAVE, window, 0};
                app.tracking = TrackMouseEvent(&t) != FALSE;
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            app.tracking = false;
            app.hover = kNone;
            redraw();
            return 0;
        case WM_SETCURSOR:
            if (LOWORD(lp) == HTCLIENT && app.hover != kNone) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
            break;
        case WM_LBUTTONUP:
            act(hitTest(GET_X_LPARAM(lp) / scale, GET_Y_LPARAM(lp) / scale));
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_SPACE || wp == VK_RETURN) toggle();
            else if (wp >= '1' && wp < '1' + kModeCount) setMode(static_cast<Mode>(wp - '1'));
            else if (wp == VK_ESCAPE) ShowWindow(window, SW_MINIMIZE);
            return 0;
        case WM_HOTKEY:
            toggle();
            return 0;
        case kEngineMessage:
            if (IsWindowVisible(window) && !IsIconic(window)) redraw();
            if (!app.engine->running()) updateTray();
            return 0;
        case kShowMessage:
            showWindow();
            return 0;
        case kTrayMessage:
            if (LOWORD(lp) == WM_LBUTTONUP) showWindow();
            else if (LOWORD(lp) == WM_RBUTTONUP) trayMenu();
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case kMenuToggle: toggle(); break;
                case kMenuAuto: setMode(Mode::Auto); break;
                case kMenuScreen: setMode(Mode::Screen); break;
                case kMenuSound: setMode(Mode::Sound); break;
                case kMenuBoth: setMode(Mode::Both); break;
                case kMenuOpen: showWindow(); break;
                case kMenuQuit: DestroyWindow(window); break;
            }
            return 0;
        case WM_SIZE:
            if (wp == SIZE_MINIMIZED) ShowWindow(window, SW_HIDE);  // lives on in the tray
            return 0;
        case WM_ACTIVATE:
            redraw();  // Dynamic Lighting may have been changed while we were away
            break;
        case WM_DPICHANGED:
            app.dpi = HIWORD(wp);
            fitToDpi(reinterpret_cast<const RECT*>(lp));
            redraw();
            return 0;
        case WM_POWERBROADCAST:
            // Never leave a keyboard write in flight across sleep.
            if (wp == PBT_APMSUSPEND && app.engine->running()) {
                app.resume = true;
                app.engine->stop();
            } else if (wp == PBT_APMRESUMEAUTOMATIC && app.resume) {
                app.resume = false;
                SetTimer(window, 1, 3000, nullptr);
            }
            return TRUE;
        case WM_TIMER:
            KillTimer(window, 1);
            app.engine->start();
            updateTray();
            redraw();
            return 0;
        case WM_QUERYENDSESSION:
            app.engine->stop();
            return TRUE;
        case WM_CLOSE:
            DestroyWindow(window);
            return 0;
        case WM_DESTROY:
            app.engine->stop();
            UnregisterHotKey(window, kHotkey);
            Shell_NotifyIconW(NIM_DELETE, &app.tray);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}

std::wstring folderOfExe() {
    wchar_t path[MAX_PATH];
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s = path;
    return s.substr(0, s.find_last_of(L'\\') + 1);
}

}  // namespace

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    bool turnOn = false, quit = false, modeGiven = false;
    EngineOptions options;

    int argc = 0;
    wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--on") turnOn = true;
        else if (a == L"--quit") quit = true;
        else if (a == L"--preview") options.preview = app.preview = true;
        else if (a == L"--blank") options.blank = true;
        else if (a == L"--capturable") app.capturable = true;  // for test screenshots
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

    const std::wstring name = folderOfExe() + (app.preview ? L"keyglow-preview" : L"keyglow");
    app.settings = name + L".ini";
    if (options.logPath.empty()) options.logPath = name + L".log";
    if (!modeGiven)
        app.mode = static_cast<Mode>(GetPrivateProfileIntW(L"keyglow", L"mode", 0, app.settings.c_str()) % kModeCount);
    app.rest = GetPrivateProfileIntW(L"keyglow", L"rest", 0, app.settings.c_str()) % 3;

    // One copy only: a second start just shows the first one's window.
    const wchar_t* const className = app.preview ? L"KeyGlow.Preview.Window" : L"KeyGlow.Window";
    HANDLE single = CreateMutexW(nullptr, TRUE, app.preview ? L"Local\\KeyGlow.Preview" : L"Local\\KeyGlow.App");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND other = FindWindowW(className, nullptr)) PostMessageW(other, quit ? WM_CLOSE : kShowMessage, 0, 0);
        return 0;
    }
    if (quit) return 0;

    gp::GdiplusStartupInput startup;
    ULONG_PTR token = 0;
    gp::GdiplusStartup(&token, &startup, nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = windowProc;
    wc.hInstance = instance;
    wc.lpszClassName = className;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
    wc.hIconSm = static_cast<HICON>(LoadImageW(instance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), 0));
    RegisterClassExW(&wc);
    app.window = CreateWindowExW(0, className, L"KeyGlow", WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX,
                                 CW_USEDEFAULT, CW_USEDEFAULT, kWidth, kHeight, nullptr, nullptr, instance, nullptr);
    const BOOL dark = TRUE;
    DwmSetWindowAttribute(app.window, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark, sizeof(dark));
    const COLORREF caption = RGB(18, 20, 25);
    DwmSetWindowAttribute(app.window, 35 /* DWMWA_CAPTION_COLOR */, &caption, sizeof(caption));

    // Keep our own window out of the capture, or the colours it shows would feed back into the keys.
    if (!(app.capturable && app.preview)) SetWindowDisplayAffinity(app.window, 0x11 /* WDA_EXCLUDEFROMCAPTURE */);

    app.engine = std::make_unique<Engine>(app.window, kEngineMessage, options);
    app.engine->setMode(app.mode);
    app.engine->setOffColour(kRest[app.rest]);
    app.dpi = GetDpiForWindow(app.window);
    fitToDpi(nullptr);

    app.tray.cbSize = sizeof(app.tray);
    app.tray.hWnd = app.window;
    app.tray.uID = 1;
    app.tray.uCallbackMessage = kTrayMessage;
    app.tray.hIcon = wc.hIconSm;
    app.taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    addTray();
    const UINT shift = app.preview ? MOD_SHIFT : 0;
    app.hotkeyOk = RegisterHotKey(app.window, kHotkey, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT | shift, 'L') != FALSE;

    ShowWindow(app.window, show);
    if (turnOn) toggle();

    MSG message;
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
        TranslateMessage(&message);
        DispatchMessageW(&message);
    }
    app.engine.reset();
    gp::GdiplusShutdown(token);
    CloseHandle(single);
    return 0;
}
