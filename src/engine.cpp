#include "engine.hpp"

#include <objbase.h>
#include <tlhelp32.h>
#include <algorithm>
#include <cwchar>
#include <deque>
#include <memory>

#include "audio.hpp"
#include "capture.hpp"
#include "colour.hpp"
#include "contention.hpp"
#include "hidden.hpp"
#include "lamp.hpp"
#include "safety.hpp"

namespace {

constexpr int kSmallChange = 6;  // colour steps too small to be worth a keyboard write

double ticksToMilliseconds(LONGLONG ticks) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return 1000.0 * ticks / f.QuadPart;
}

bool processRunning(const wchar_t* name) {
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

std::wstring widen(const std::string& s) { return std::wstring(s.begin(), s.end()); }

std::string narrow(const std::wstring& s) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), nullptr, 0, nullptr, nullptr);
    std::string out(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.c_str(), (int)s.size(), out.data(), n, nullptr, nullptr);
    return out;
}

double median(std::deque<double> values) {
    if (values.empty()) return 0;
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
}

}  // namespace

std::wstring whyUnsafe() {
    if (dynamicLightingOn())
        return L"Turn off Dynamic Lighting first (Settings > Personalisation). "
               L"Two programs writing to this keyboard can crash Windows.";
    for (const wchar_t* other : {L"OpenRGB.exe", L"SignalRgb.exe"})
        if (processRunning(other))
            return std::wstring(L"Close ") + other +
                   L" first. Two programs writing to this keyboard at once can crash Windows.";
    return {};
}

Engine::Engine(HWND notify, UINT message, EngineOptions options)
    : notify_(notify), message_(message), options_(std::move(options)),
      stopEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {
    if (!options_.logPath.empty()) log_ = _wfopen(options_.logPath.c_str(), L"a");
}

Engine::~Engine() {
    stop();
    if (log_) std::fclose(log_);
    CloseHandle(stopEvent_);
}

void Engine::log(const std::string& line) {
    if (!log_) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(log_, "%04d-%02d-%02d %02d:%02d:%02d.%03d %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                 t.wSecond, t.wMilliseconds, line.c_str());
    std::fflush(log_);
}

void Engine::setOffColour(Rgb colour) {
    std::lock_guard<std::mutex> guard(lock_);
    off_ = colour;
}

Snapshot Engine::snapshot() {
    std::lock_guard<std::mutex> guard(lock_);
    Snapshot s = state_;
    s.running = running_;
    return s;
}

void Engine::start() {
    if (running_) return;
    if (thread_.joinable()) thread_.join();
    ResetEvent(stopEvent_);
    {
        std::lock_guard<std::mutex> guard(lock_);
        state_.problem.clear();
        state_.delayMs = 0;
    }
    running_ = true;
    thread_ = std::thread([this] { work(); });
}

void Engine::stop() {
    SetEvent(stopEvent_);
    if (thread_.joinable()) thread_.join();
    running_ = false;
}

void Engine::fail(const std::wstring& problem) {
    log("stopped: " + narrow(problem));
    std::lock_guard<std::mutex> guard(lock_);
    state_.problem = problem;
}

void Engine::work() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    std::unique_ptr<Keyboard> keyboard;
    if (options_.preview) keyboard = std::make_unique<FakeKeyboard>();
    else keyboard = std::make_unique<LampDevice>();

    std::string error;
    std::wstring unsafe = options_.preview ? std::wstring() : whyUnsafe();
    if (!unsafe.empty()) {
        fail(unsafe);
    } else if (!keyboard->open(error)) {
        fail(L"Keyboard: " + widen(error));
    } else if (!keyboard->takeControl()) {
        fail(L"The keyboard refused to hand over its lights.");
    } else {
        log(options_.preview          ? "started (preview, keyboard untouched)"
            : keyboard->exclusive() ? "started, keyboard held exclusively"
                                    : "started, keyboard shared with other programs");
        const int n = keyboard->lampCount();
        std::vector<float> lampX;
        for (int i = 0; i < n; ++i) lampX.push_back(keyboard->lampFraction(i));
        {
            std::lock_guard<std::mutex> guard(lock_);
            state_.lampX = lampX;
            state_.zones.assign(n, Rgb{});
        }
        // Sound colours come bass to treble; give them to the lamps from left to right.
        std::vector<int> leftToRight;
        for (int i = 0; i < n; ++i) leftToRight.push_back(i);
        std::sort(leftToRight.begin(), leftToRight.end(), [&](int a, int b) { return lampX[a] < lampX[b]; });

        ScreenCapture capture;
        AudioLoopback audio;
        ContentionWatch watch;
        HiddenPicture picture;
        std::vector<Rgb> screen(n), shown;
        std::deque<double> writes, delays;
        bool protectedVideo = false, dark = false, firstWrite = true, contended = false;
        ULONGLONG checked = 0, lost = 0;
        LONGLONG presentTime = 0;
        long updates = 0;

        while (!pause(0)) {
            const ULONGLONG now = GetTickCount64();
            if (!options_.preview && now - checked >= 1000) {
                checked = now;
                unsafe = whyUnsafe();
                if (!unsafe.empty()) {
                    fail(unsafe);
                    break;
                }
            }

            const Mode mode = static_cast<Mode>(mode_.load());
            bool fresh = false;
            if (options_.blank) {
                dark = true;
                if (pause(30)) break;
            } else if (mode != Mode::Sound) {
                ScreenCapture::Frame frame;
                // While listening too, do not sit waiting for the screen to change.
                const bool listening = mode == Mode::Both || (mode == Mode::Auto && state_.usingSound);
                switch (capture.next(frame, listening ? 0 : 50)) {
                    case ScreenCapture::Result::NewFrame:
                        protectedVideo = frame.protectedContent;
                        screen = zoneColours(frame.image, lampX);
                        dark = mostlyBlack(frame.image);
                        presentTime = frame.presentTime;
                        fresh = true;
                        lost = 0;
                        break;
                    case ScreenCapture::Result::NoChange:
                        lost = 0;
                        break;
                    case ScreenCapture::Result::Unavailable:
                        // Lock screen or admin prompt: after a second, go dark rather than freeze.
                        if (!lost) lost = now;
                        else if (now - lost > 1000) screen.assign(n, Rgb{}), dark = false;
                        if (pause(100)) continue;
                        break;
                }
            }

            const bool hidden = picture.update(dark, now);
            const bool useSound = mode == Mode::Sound || (mode == Mode::Auto && hidden);
            std::vector<Rgb> target = screen;
            if (useSound) {
                const std::vector<Rgb> bands = audio.colours(n);
                for (int i = 0; i < n; ++i) target[leftToRight[i]] = bands[i];
                fresh = false;
            } else if (mode == Mode::Both) {
                const std::vector<Rgb> bands = audio.colours(n);
                for (int i = 0; i < n; ++i) target[leftToRight[i]] = pulseColour(screen[leftToRight[i]], bands[i]);
                fresh = false;  // a write here may be for the sound, so it says nothing about screen delay
            }

            if (!shown.empty() && !differs(target, shown, kSmallChange) &&
                !(differs(target, shown, 1) && target == std::vector<Rgb>(n))) {
                {
                    std::lock_guard<std::mutex> guard(lock_);
                    state_.usingSound = useSound;
                }
                if ((useSound || mode == Mode::Both) && pause(30)) break;
                continue;
            }

            // Checked before every write: Dynamic Lighting can be switched on at any moment.
            if (!options_.preview && dynamicLightingOn()) {
                checked = 0;
                continue;
            }
            if (!keyboard->show(target)) {
                fail(L"The keyboard stopped accepting colours. Turn KeyGlow on again to retry.");
                contended = true;
                break;
            }
            const double took = keyboard->lastWriteMs();
            shown = target;
            ++updates;

            const auto verdict = watch.check(took, firstWrite, now);
            if (verdict != ContentionWatch::Verdict::Fine) {
                char note[96];
                std::snprintf(note, sizeof(note), "slow write (%.0f ms): another program may be writing", took);
                log(note);
                if (verdict == ContentionWatch::Verdict::Stop) {
                    fail(L"Another program seems to be writing to the keyboard, so KeyGlow stopped to avoid a crash.");
                    contended = true;
                    break;
                }
                if (pause(1500)) break;
            }
            // The first write includes a one second wait inside HP's driver, so it is not typical.
            if (!firstWrite) {
                writes.push_back(took);
                if (writes.size() > 64) writes.pop_front();
                if (fresh && presentTime) {
                    LARGE_INTEGER t;
                    QueryPerformanceCounter(&t);
                    delays.push_back(ticksToMilliseconds(t.QuadPart - presentTime));
                    if (delays.size() > 64) delays.pop_front();
                }
            }
            firstWrite = false;

            {
                std::lock_guard<std::mutex> guard(lock_);
                state_.zones = target;
                state_.usingSound = useSound;
                state_.usingBoth = mode == Mode::Both;
                state_.delayMs = static_cast<int>(median(delays) + 0.5);
            }
            if (options_.everyFrame) {
                std::string line = useSound ? "sound" : mode == Mode::Both ? "both" : "screen";
                char part[64];
                for (const Rgb& c : target) {
                    std::snprintf(part, sizeof(part), " #%02X%02X%02X", c.r, c.g, c.b);
                    line += part;
                }
                std::snprintf(part, sizeof(part), " write=%.0fms delay=%.0fms%s", took,
                              delays.empty() ? 0.0 : delays.back(), protectedVideo ? " masked" : "");
                log(line + part);
            }
            PostMessageW(notify_, message_, 0, 0);
        }

        // Leave the keys in the chosen resting colour and hand them back.
        Rgb off;
        {
            std::lock_guard<std::mutex> guard(lock_);
            off = off_;
            state_.zones.assign(n, off);
        }
        if (!contended && (options_.preview || !dynamicLightingOn())) keyboard->show(std::vector<Rgb>(n, off));
        keyboard->release();
        char summary[160];
        std::snprintf(summary, sizeof(summary), "finished: %ld updates, typical write %.0f ms, screen to keys %.0f ms",
                      updates, median(writes), median(delays));
        log(summary);
    }
    keyboard->close();
    running_ = false;
    PostMessageW(notify_, message_, 0, 0);
    CoUninitialize();
}
