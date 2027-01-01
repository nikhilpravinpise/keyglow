#include "engine.hpp"

#include <objbase.h>
#include <algorithm>
#include <deque>
#include <exception>

#include "colour.hpp"
#include "contention.hpp"
#include "hidden.hpp"
#include "zones.hpp"

namespace {

constexpr int kSmallChange = 6;             // colour steps too small to be worth a keyboard write
constexpr ULONGLONG kBlindAfter = 1000;     // screen unreadable this long: stop showing the old picture
constexpr ULONGLONG kComplainAfter = 5000;  // and this long: say so
constexpr ULONGLONG kIdleAfter = 5000;      // a source not needed for this long is closed

double ticksToMilliseconds(LONGLONG ticks) {
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return 1000.0 * ticks / f.QuadPart;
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

Engine::Engine(HWND notify, UINT message, EngineParts parts, EngineOptions options)
    : window_(notify), message_(message), parts_(std::move(parts)), options_(std::move(options)),
      stopEvent_(CreateEventW(nullptr, TRUE, FALSE, nullptr)), doneEvent_(CreateEventW(nullptr, TRUE, TRUE, nullptr)) {
    if (!options_.logPath.empty()) log_ = _wfopen(options_.logPath.c_str(), L"a");
}

Engine::~Engine() {
    requestStop();
    if (thread_.joinable()) thread_.join();
    if (log_) std::fclose(log_);
    CloseHandle(stopEvent_);
    CloseHandle(doneEvent_);
}

void Engine::log(const std::string& line) {
    std::lock_guard<std::mutex> guard(logLock_);
    if (!log_) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    std::fprintf(log_, "%04d-%02d-%02d %02d:%02d:%02d.%03d %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute,
                 t.wSecond, t.wMilliseconds, line.c_str());
    std::fflush(log_);
}

void Engine::notify() {
    if (window_) PostMessageW(window_, message_, 0, 0);
}

void Engine::setOffColour(Rgb colour) {
    std::lock_guard<std::mutex> guard(lock_);
    off_ = colour;
}

Snapshot Engine::snapshot() {
    std::lock_guard<std::mutex> guard(lock_);
    Snapshot s = snapshot_;
    s.state = state_;
    return s;
}

void Engine::start() {
    if (state_ != State::Off) return;
    if (thread_.joinable()) thread_.join();  // it has finished; this only collects it
    ResetEvent(stopEvent_);
    ResetEvent(doneEvent_);
    {
        std::lock_guard<std::mutex> guard(lock_);
        const unsigned run = snapshot_.run + 1;
        snapshot_ = Snapshot{};
        snapshot_.run = run;
    }
    state_ = State::Starting;
    leaveDark_ = false;
    thread_ = std::thread([this] { work(); });
}

void Engine::requestStop(bool leaveDark) {
    leaveDark_ = leaveDark;
    State expected = State::Starting;
    if (!state_.compare_exchange_strong(expected, State::Stopping)) {
        expected = State::On;
        if (!state_.compare_exchange_strong(expected, State::Stopping)) return;
    }
    SetEvent(stopEvent_);
    notify();
}

bool Engine::waitStopped(DWORD ms) { return WaitForSingleObject(doneEvent_, ms) == WAIT_OBJECT_0; }

void Engine::fail(const std::wstring& problem, bool worthRetrying) {
    log("stopped: " + narrow(problem));
    std::lock_guard<std::mutex> guard(lock_);
    snapshot_.problem = problem;
    snapshot_.worthRetrying = worthRetrying;
}

void Engine::work() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    {
        std::unique_ptr<Keyboard> keyboard;
        Hold hold;
        try {
            keyboard = parts_.keyboard();
            drive(*keyboard, hold);
        } catch (const std::exception& e) {
            fail(L"KeyGlow hit an internal error: " + widen(e.what()), false);
        } catch (...) {
            fail(L"KeyGlow hit an internal error.", false);
        }
        try {
            if (keyboard) handBack(*keyboard, hold);
        } catch (...) {
            log("could not hand the keyboard back");
        }
    }
    CoUninitialize();
    state_ = State::Off;
    SetEvent(doneEvent_);
    notify();
}

// Leaves the keys in the chosen resting colour and gives them back to the keyboard.
void Engine::handBack(Keyboard& keyboard, const Hold& hold) {
    if (hold.held) {
        Rgb off;
        {
            std::lock_guard<std::mutex> guard(lock_);
            off = leaveDark_ ? Rgb{} : off_;
            snapshot_.zones.assign(snapshot_.zones.size(), off);
        }
        if (hold.contended || !parts_.unsafe().empty()) {
            // Another program may be writing: let it finish, then send one request and no colours.
            Sleep(kQuietBeforeRelease);
        } else {
            keyboard.show(std::vector<Rgb>(keyboard.lampCount(), off));
        }
        keyboard.release();
    }
    keyboard.close();
}

void Engine::drive(Keyboard& keyboard, Hold& hold) {
    std::string error;
    if (!keyboard.present(error)) {
        fail(L"Keyboard: " + widen(error) + L".", true);
        return;
    }
    // Looked for before opening: opening already talks to the keyboard.
    std::wstring unsafe = parts_.unsafe();
    if (!unsafe.empty()) {
        fail(unsafe, false);
        return;
    }
    const auto stopRequested = [this] { return pause(0); };
    if (!keyboard.open(error, stopRequested)) {
        if (!stopRequested()) fail(L"Keyboard: " + widen(error) + L".", true);
        return;
    }
    if (stopRequested()) return;
    if (!keyboard.takeControl()) {
        fail(L"The keyboard refused to hand over its lights.", true);
        return;
    }
    hold.held = true;
    log("started, " + keyboard.describe() +
        (keyboard.exclusive() ? ", held exclusively" : ", shared with other programs"));

    const int lampCount = keyboard.lampCount();
    std::vector<float> lampX;
    for (int i = 0; i < lampCount; ++i) lampX.push_back(keyboard.lampFraction(i));
    const Zones zones = zonesFor(lampX);
    const int count = static_cast<int>(zones.x.size());
    // Sound colours come bass to treble; give them to the zones from left to right.
    std::vector<int> leftToRight;
    for (int i = 0; i < count; ++i) leftToRight.push_back(i);
    std::sort(leftToRight.begin(), leftToRight.end(), [&](int a, int b) { return zones.x[a] < zones.x[b]; });
    {
        std::lock_guard<std::mutex> guard(lock_);
        snapshot_.zoneX = zones.x;
        snapshot_.zones.assign(count, Rgb{});
    }
    State expected = State::Starting;
    state_.compare_exchange_strong(expected, State::On);
    notify();

    std::unique_ptr<ScreenSource> screen;
    std::unique_ptr<AudioSource> audio;
    ContentionWatch watch;
    HiddenPicture hiddenPicture;
    const std::vector<Rgb> black(count);
    std::vector<Rgb> picture(count), shown;
    std::deque<double> writes, delays;
    bool protectedVideo = false, dark = false, blind = false, noScreen = false, usingSound = false, firstWrite = true;
    ULONGLONG checked = GetTickCount64(), lost = 0, tryScreenAt = 0, screenUsed = 0, soundUsed = 0;
    LONGLONG presentTime = 0, readyAt = 0;  // readyAt: when the first write, a slow one, was over
    long updates = 0;

    while (!pause(0)) {
        const ULONGLONG now = GetTickCount64();
        if (now - checked >= 1000) {
            checked = now;
            unsafe = parts_.unsafe();
            if (!unsafe.empty()) {
                fail(unsafe, false);
                hold.contended = true;
                break;
            }
        }

        const Mode mode = static_cast<Mode>(mode_.load());
        const bool both = mode == Mode::Both;
        bool fresh = false;
        if (options_.blank) {
            dark = true;
            if (pause(30)) break;
        } else if (mode != Mode::Sound) {
            if (!screen) screen = parts_.screen();
            screenUsed = now;
            // While listening too, do not sit waiting for the screen to change.
            const bool listening = both || (mode == Mode::Auto && usingSound);
            if (now >= tryScreenAt) {
                ScreenSource::Frame frame;
                switch (screen->next(frame, listening || lost ? 0 : 50)) {
                    case ScreenSource::Result::NewFrame:
                        protectedVideo = frame.protectedContent;
                        picture = zoneColours(frame.image, zones.x);
                        dark = mostlyBlack(frame.image);
                        presentTime = frame.presentTime;
                        fresh = true;
                        blind = noScreen = false;
                        lost = 0;
                        break;
                    case ScreenSource::Result::NoChange:
                        blind = noScreen = false;
                        lost = 0;
                        break;
                    case ScreenSource::Result::Unavailable:
                        // Lock screen, admin prompt, or a mode that cannot be captured.
                        if (!lost) lost = now;
                        if (now - lost >= kBlindAfter) {
                            blind = true;
                            dark = false;
                        }
                        noScreen = now - lost >= kComplainAfter;
                        tryScreenAt = now + (now - lost >= 3000 ? 1000 : 100);
                        break;
                }
            } else if (!listening && pause(50)) {
                break;
            }
        }
        if (screen && mode == Mode::Sound && now - screenUsed >= kIdleAfter) {
            screen.reset();
            blind = noScreen = false;
            lost = tryScreenAt = 0;
        }

        const bool hidden = hiddenPicture.update(dark, now);
        usingSound = mode == Mode::Sound || (mode == Mode::Auto && hidden);
        const bool hears = usingSound || both;
        std::vector<Rgb> target = picture;
        bool noSound = false;
        if (hears) {
            if (!audio) audio = parts_.audio();
            soundUsed = now;
            const std::vector<Rgb> bands = audio->colours(count);
            for (int i = 0; i < count; ++i) {
                const int z = leftToRight[i];
                // With no picture to colour the pulse, Both shows the sound's own colours.
                target[z] = both && !blind ? pulseColour(picture[z], bands[i]) : bands[i];
            }
            noSound = !audio->available();
            fresh = false;  // a write here may be for the sound, so it says nothing about screen delay
        } else {
            if (audio && now - soundUsed >= kIdleAfter) audio.reset();
            if (blind) {
                std::lock_guard<std::mutex> guard(lock_);
                target.assign(count, off_);
            }
        }

        bool changed;
        {
            std::lock_guard<std::mutex> guard(lock_);
            changed = snapshot_.usingSound != usingSound || snapshot_.usingBoth != both ||
                      snapshot_.noSound != noSound || snapshot_.noScreen != noScreen;
            snapshot_.usingSound = usingSound;
            snapshot_.usingBoth = both;
            snapshot_.noSound = noSound;
            snapshot_.noScreen = noScreen;
        }
        if (changed) notify();

        if (!shown.empty() && !differs(target, shown, kSmallChange) && !(differs(target, shown, 1) && target == black)) {
            if (hears && pause(30)) break;
            continue;
        }

        // Checked before every write: Dynamic Lighting can be switched on at any moment.
        if (parts_.lightingTakenOver()) {
            checked = 0;
            if (pause(50)) break;
            continue;
        }
        std::vector<Rgb> lamps(lampCount);
        for (int i = 0; i < lampCount; ++i) lamps[i] = target[zones.of[i]];
        if (!keyboard.show(lamps)) {
            fail(L"The keyboard stopped accepting colours.", true);
            hold.contended = true;
            break;
        }
        const double took = keyboard.lastWriteMs();
        shown = target;
        ++updates;

        const auto verdict = watch.check(took, firstWrite, now);
        if (verdict != ContentionWatch::Verdict::Fine) {
            char note[96];
            std::snprintf(note, sizeof(note), "slow write (%.0f ms): another program may be writing", took);
            log(note);
            if (verdict == ContentionWatch::Verdict::Stop) {
                fail(L"Another program seems to be writing to the keyboard, so KeyGlow stopped to avoid a crash.",
                     false);
                hold.contended = true;
                break;
            }
            Sleep(1500);  // even if asked to stop: never follow a slow write closely with another
        }
        // The first write includes a one second wait inside HP's driver, so it is not typical.
        if (!firstWrite) {
            writes.push_back(took);
            if (writes.size() > 64) writes.pop_front();
            if (fresh && presentTime > readyAt) {
                LARGE_INTEGER t;
                QueryPerformanceCounter(&t);
                delays.push_back(ticksToMilliseconds(t.QuadPart - presentTime));
                if (delays.size() > 64) delays.pop_front();
            }
        }
        if (firstWrite) {
            LARGE_INTEGER t;
            QueryPerformanceCounter(&t);
            readyAt = t.QuadPart;  // pictures that waited for it say nothing about the usual delay
            firstWrite = false;
        }

        {
            std::lock_guard<std::mutex> guard(lock_);
            snapshot_.wrote = true;
            snapshot_.zones = target;
            snapshot_.delayMs = static_cast<int>(median(delays) + 0.5);
        }
        if (options_.everyFrame) {
            std::string line = usingSound ? "sound" : both ? "both" : "screen";
            char part[64];
            for (const Rgb& c : target) {
                std::snprintf(part, sizeof(part), " #%02X%02X%02X", c.r, c.g, c.b);
                line += part;
            }
            std::snprintf(part, sizeof(part), " write=%.0fms delay=%.0fms%s", took,
                          delays.empty() ? 0.0 : delays.back(), protectedVideo ? " masked" : "");
            log(line + part);
        }
        notify();
    }

    char summary[160];
    std::snprintf(summary, sizeof(summary), "finished: %ld updates, typical write %.0f ms, screen to keys %.0f ms",
                  updates, median(writes), median(delays));
    log(summary);
}
