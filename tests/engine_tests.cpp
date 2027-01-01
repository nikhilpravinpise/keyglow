// The engine and everything that decides when it runs, with a pretend keyboard, screen and speakers.
#include <algorithm>
#include <atomic>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "../src/engine.hpp"
#include "../src/hotkey.hpp"
#include "../src/lifecycle.hpp"
#include "../src/settings.hpp"
#include "../src/zones.hpp"
#include "check.hpp"

namespace {

// Everything the pretend hardware was asked to do, and how it should behave.
struct World {
    std::mutex lock;
    std::vector<std::vector<Rgb>> shows;
    std::vector<ULONGLONG> showTimes;
    ULONGLONG releasedAt = 0, unsafeAt = 0;
    int opens = 0, takes = 0, releases = 0, closes = 0, live = 0, mostLive = 0;

    int lamps = 4;
    std::atomic<bool> present{true}, opensSlowly{false}, showWorks{true}, unsafe{false}, takenOver{false};
    std::atomic<bool> screenWorks{true}, soundWorks{true}, throwOnShow{false};
    std::atomic<int> writeMs{125}, showTakes{5};

    size_t showCount() {
        std::lock_guard<std::mutex> guard(lock);
        return shows.size();
    }
    std::vector<Rgb> lastShow() {
        std::lock_guard<std::mutex> guard(lock);
        return shows.empty() ? std::vector<Rgb>{} : shows.back();
    }
};

struct TestKeyboard : Keyboard {
    World& w;
    explicit TestKeyboard(World& world) : w(world) {
        std::lock_guard<std::mutex> guard(w.lock);
        w.mostLive = std::max(w.mostLive, ++w.live);
    }
    ~TestKeyboard() override {
        std::lock_guard<std::mutex> guard(w.lock);
        --w.live;
    }
    bool present(std::string& error) override {
        if (!w.present) error = "no supported lighting keyboard was found on this PC";
        return w.present;
    }
    bool open(std::string&, const std::function<bool()>& cancelled) override {
        ++w.opens;
        for (int i = 0; w.opensSlowly && i < 300; ++i) {
            if (cancelled()) return false;
            Sleep(10);
        }
        return true;
    }
    void close() override { ++w.closes; }
    int lampCount() const override { return w.lamps; }
    float lampFraction(int lamp) const override { return (lamp + 0.5f) / w.lamps; }
    bool takeControl() override {
        ++w.takes;
        return true;
    }
    bool release() override {
        std::lock_guard<std::mutex> guard(w.lock);
        ++w.releases;
        w.releasedAt = GetTickCount64();
        return true;
    }
    bool show(const std::vector<Rgb>& colours) override {
        if (w.throwOnShow.exchange(false)) throw std::runtime_error("boom");
        Sleep(w.showTakes);
        std::lock_guard<std::mutex> guard(w.lock);
        w.shows.push_back(colours);
        w.showTimes.push_back(GetTickCount64());
        return w.showWorks;
    }
    double lastWriteMs() const override { return w.writeMs; }
};

// A screen that keeps changing between two reds, so that there is always something to write.
struct TestScreen : ScreenSource {
    World& w;
    std::vector<uint8_t> pixels = std::vector<uint8_t>(16 * 8 * 4, 0);
    int frames = 0;
    explicit TestScreen(World& world) : w(world) {}
    Result next(Frame& frame, int) override {
        if (!w.screenWorks) return Result::Unavailable;
        Sleep(10);
        const bool red = ++frames % 2 != 0;
        for (size_t i = 0; i < pixels.size(); i += 4) pixels[i + 2] = 200, pixels[i + 1] = red ? 0 : 200;
        frame.image = Image{16, 8, 16 * 4, pixels.data()};
        frame.presentTime = 0;
        return Result::NewFrame;
    }
};

struct TestAudio : AudioSource {
    World& w;
    explicit TestAudio(World& world) : w(world) {}
    std::vector<Rgb> colours(int zones) override { return std::vector<Rgb>(zones, Rgb{0, 0, 31}); }
    bool available() const override { return w.soundWorks; }
};

EngineParts partsFor(World& w) {
    EngineParts p;
    p.keyboard = [&w] { return std::make_unique<TestKeyboard>(w); };
    p.screen = [&w] { return std::make_unique<TestScreen>(w); };
    p.audio = [&w] { return std::make_unique<TestAudio>(w); };
    p.unsafe = [&w] {
        if (!w.unsafe) return std::wstring();
        if (!w.unsafeAt) w.unsafeAt = GetTickCount64();
        return std::wstring(L"not safe");
    };
    p.lightingTakenOver = [&w] { return w.takenOver.load(); };
    return p;
}

bool until(const std::function<bool()>& condition, DWORD ms = 4000) {
    const ULONGLONG end = GetTickCount64() + ms;
    while (!condition()) {
        if (GetTickCount64() > end) return false;
        Sleep(5);
    }
    return true;
}

const Rgb kResting{212, 120, 0};
bool allResting(const std::vector<Rgb>& c) {
    return !c.empty() && std::all_of(c.begin(), c.end(), [](Rgb x) { return x == kResting; });
}

void testRunsAndHandsBack() {
    World w;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Screen);
    CHECK(engine.state() == State::Off && engine.waitStopped(0), "engine: begins off");
    engine.start();
    CHECK(until([&] { return w.showCount() >= 3; }), "engine: writes the screen's colours");
    CHECK(engine.state() == State::On && engine.snapshot().wrote, "engine: says it is on and the keys have colours");
    engine.requestStop();
    CHECK(engine.waitStopped(3000) && engine.state() == State::Off, "engine: stops when asked");
    CHECK(allResting(w.lastShow()), "engine: leaves the keys in the resting colour");
    CHECK(w.takes == 1 && w.releases == 1 && w.closes >= 1 && w.live == 0, "engine: hands the keyboard back once");
    CHECK(engine.snapshot().problem.empty(), "engine: a requested stop is not a problem");
    engine.start();
    until([&] { return engine.snapshot().wrote; });
    engine.requestStop(true);  // asleep, or the display is off
    engine.waitStopped(3000);
    CHECK(w.lastShow() == std::vector<Rgb>(4), "engine: with nobody to see them the keys are left dark");
    engine.start();
    until([&] { return engine.snapshot().wrote; });
    engine.requestStop();
    engine.waitStopped(3000);
    CHECK(allResting(w.lastShow()), "engine: and the next stop is in the resting colour again");
}

void testStopWhileOpening() {
    World w;
    w.opensSlowly = true;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.start();
    CHECK(until([&] { return w.opens == 1; }), "engine: opening");
    CHECK(engine.state() == State::Starting, "engine: says it is starting");
    const ULONGLONG before = GetTickCount64();
    engine.requestStop();
    CHECK(GetTickCount64() - before < 100, "engine: asking for a stop does not wait");
    CHECK(engine.waitStopped(1000), "engine: a slow open is abandoned");
    CHECK(w.takes == 0 && w.shows.empty() && w.releases == 0, "engine: nothing was changed on the keyboard");
    CHECK(!engine.snapshot().wrote, "engine: no colours reached the keys");
    CHECK(engine.snapshot().problem.empty(), "engine: and that is not a problem");
}

void testNeverTwoAtOnce() {
    World w;
    w.showTakes = 300;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Screen);
    for (int i = 0; i < 4; ++i) {
        engine.start();
        until([&] { return engine.state() == State::On; });
        Sleep(50);
        engine.requestStop();
        engine.start();  // refused: still handing back
        CHECK(engine.state() != State::Starting, "engine: no new start while stopping");
        engine.waitStopped(3000);
    }
    CHECK(w.mostLive == 1 && w.takes == 4 && w.releases == 4, "engine: one worker at a time");
}

// After another program may be writing: no more colours, a quiet gap, then only the release.
void testContention() {
    World w;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Screen);
    engine.start();
    until([&] { return w.showCount() >= 3; });
    w.writeMs = 400;  // something is queueing behind us
    const size_t before = w.showCount();
    CHECK(engine.waitStopped(12000), "engine: repeated slow writes stop it");
    CHECK(w.showCount() - before <= 4, "engine: after the third strike nothing more is written");
    CHECK(!allResting(w.lastShow()), "engine: not even the resting colour");
    CHECK(w.releases == 1 && w.releasedAt - w.showTimes.back() >= Engine::kQuietBeforeRelease - 50,
          "engine: one release, after a quiet gap");
    const Snapshot s = engine.snapshot();
    CHECK(!s.problem.empty() && !s.worthRetrying, "engine: says why, and does not retry");
}

void testUnsafe() {
    {
        World w;
        w.unsafe = true;
        Engine engine(nullptr, 0, partsFor(w), {});
        engine.start();
        engine.waitStopped(2000);
        CHECK(w.opens == 0 && w.shows.empty() && w.releases == 0, "engine: unsafe at the start, the keyboard is not opened");
        CHECK(engine.snapshot().problem == L"not safe", "engine: and says why");
    }
    World w;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Screen);
    engine.start();
    until([&] { return w.showCount() >= 2; });
    w.unsafe = true;  // say, Dynamic Lighting switched on
    CHECK(engine.waitStopped(6000), "engine: stops when it becomes unsafe");
    CHECK(w.showTimes.back() <= w.unsafeAt + 20 && !allResting(w.lastShow()), "engine: writes no colour once unsafe");
    CHECK(w.releases == 1 && w.releasedAt - w.unsafeAt >= Engine::kQuietBeforeRelease - 50,
          "engine: releases after a quiet gap");
}

void testTakenOver() {
    World w;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Screen);
    engine.start();
    until([&] { return w.showCount() >= 2; });
    w.takenOver = true;  // the cheap check sees it before the once-a-second one does
    Sleep(30);
    const size_t count = w.showCount();
    Sleep(300);
    CHECK(w.showCount() == count, "engine: nothing is written while Windows is driving the keyboard");
    engine.requestStop();
    engine.waitStopped(5000);
}

void testFailures() {
    {
        World w;
        w.present = false;
        Engine engine(nullptr, 0, partsFor(w), {});
        engine.start();
        engine.waitStopped(2000);
        const Snapshot s = engine.snapshot();
        CHECK(w.opens == 0 && s.problem.find(L"no supported lighting keyboard") != std::wstring::npos && s.worthRetrying,
              "engine: no keyboard is said plainly");
    }
    {
        World w;
        Engine engine(nullptr, 0, partsFor(w), {});
        engine.setMode(Mode::Screen);
        engine.start();
        until([&] { return w.showCount() >= 2; });
        w.showWorks = false;
        CHECK(engine.waitStopped(5000), "engine: a refused write stops it");
        const size_t count = w.showCount();
        CHECK(!allResting(w.lastShow()) && w.releases == 1 && w.showCount() == count,
              "engine: then sends no colour, only the release");
        CHECK(engine.snapshot().worthRetrying, "engine: a refused write may pass");
    }
    World w;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Screen);
    engine.start();
    until([&] { return w.showCount() >= 2; });
    w.throwOnShow = true;
    CHECK(engine.waitStopped(5000), "engine: an unexpected error stops it");
    CHECK(w.releases == 1 && w.live == 0 && !engine.snapshot().problem.empty(),
          "engine: and the keyboard is still handed back");
}

void testScreenLost() {
    World w;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Screen);
    engine.start();
    until([&] { return w.showCount() >= 2; });
    w.screenWorks = false;  // lock screen or admin prompt
    const ULONGLONG lost = GetTickCount64();
    CHECK(until([&] { return allResting(w.lastShow()); }, 3000), "engine: an unreadable screen shows the resting colour");
    CHECK(GetTickCount64() - lost >= 900, "engine: but not for a blink");
    CHECK(engine.state() == State::On && !engine.snapshot().noScreen, "engine: and stays on without complaint at first");
    CHECK(until([&] { return engine.snapshot().noScreen; }, 6000), "engine: after a while it says so");
    engine.setMode(Mode::Both);
    CHECK(until([&] { return w.lastShow() == std::vector<Rgb>(4, Rgb{0, 0, 31}); }),
          "engine: both mode falls back to the sound's colours");
    w.screenWorks = true;
    CHECK(until([&] { return !engine.snapshot().noScreen && w.lastShow() != std::vector<Rgb>(4, Rgb{0, 0, 31}); }),
          "engine: the screen coming back is picked up");
    engine.requestStop();
    engine.waitStopped(5000);
}

void testNoSound() {
    World w;
    w.soundWorks = false;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Sound);
    engine.start();
    CHECK(until([&] { return engine.snapshot().noSound; }), "engine: no sound device is reported");
    CHECK(until([&] { return w.lastShow() == std::vector<Rgb>(4, Rgb{0, 0, 31}); }), "engine: and the keys keep their glow");
    engine.requestStop();
    engine.waitStopped(5000);
}

void testManyLamps() {
    World w;
    w.lamps = 100;
    Engine engine(nullptr, 0, partsFor(w), {});
    engine.setMode(Mode::Screen);
    engine.start();
    until([&] { return w.showCount() >= 2; });
    CHECK(engine.snapshot().zones.size() == 4 && w.lastShow().size() == 100, "zones: many lamps are lit as four zones");
    engine.requestStop();
    engine.waitStopped(5000);

    const Zones four = zonesFor({0.12f, 0.25f, 0.54f, 0.93f});
    CHECK((four.x == std::vector<float>{0.12f, 0.25f, 0.54f, 0.93f} && four.of == std::vector<int>{0, 1, 2, 3}),
          "zones: four lamps are their own zones");
    const Zones keys = zonesFor({0.0f, 0.1f, 0.2f, 0.3f, 0.5f, 0.6f, 0.76f, 0.9f, 1.0f});
    CHECK((keys.of == std::vector<int>{0, 0, 0, 1, 2, 2, 3, 3, 3}), "zones: split from left to right");
}

void testLifecycle() {
    Lifecycle life;
    CHECK(!life.shouldRun(), "lifecycle: off until asked");
    life.want(true);
    CHECK(life.shouldRun(), "lifecycle: on when asked");

    life.suspend(), life.suspend();
    CHECK(!life.shouldRun(), "lifecycle: asleep");
    CHECK(life.resume() && !life.resume() && !life.shouldRun(), "lifecycle: waking waits, once");
    life.settled();
    CHECK(life.shouldRun(), "lifecycle: then comes back");

    life.suspend();
    CHECK(life.resume(), "lifecycle: woken");
    life.suspend();
    life.settled();  // the earlier wait ends while asleep again
    CHECK(!life.shouldRun(), "lifecycle: nothing starts while asleep");
    life.resume();
    life.want(false);
    life.settled();
    CHECK(!life.shouldRun(), "lifecycle: turned off while waking, it stays off");

    life.suspend();
    CHECK(!life.resume() && !life.shouldRun(), "lifecycle: waking does not turn on what was off");

    life.want(true);
    CHECK(!life.display(false) && !life.shouldRun(), "lifecycle: display off");
    CHECK(life.display(true) && !life.shouldRun(), "lifecycle: display back, wait a moment");
    life.settled();
    CHECK(life.shouldRun() && !life.display(true), "lifecycle: on again; repeats are ignored");

    life.session(false);
    CHECK(!life.shouldRun(), "lifecycle: someone else's screen");
    life.session(true);
    CHECK(life.shouldRun(), "lifecycle: back");

    life.ran();  // it came up and worked, so the retries granted for waking are spent
    CHECK(!life.failed(true) && !life.wanted(), "lifecycle: a failure after that withdraws the request");
    life.want(true), life.suspend(), life.resume(), life.settled();
    int retries = 0;
    while (life.failed(true)) ++retries, life.settled();
    CHECK(retries == Lifecycle::kRetriesAfterWake && !life.wanted(), "lifecycle: a few retries after waking, then stop");
    life.want(true), life.suspend(), life.resume(), life.settled();
    CHECK(!life.failed(false), "lifecycle: contention is never retried");
}

void testHotkey() {
    const Hotkey l = parseHotkey(L"Ctrl+Alt+L");
    CHECK(l.modifiers == (MOD_CONTROL | MOD_ALT) && l.key == 'L' && hotkeyName(l) == L"Ctrl+Alt+L", "hotkey: the default");
    const Hotkey f = parseHotkey(L"ctrl + shift + f9");
    CHECK(f.modifiers == (MOD_CONTROL | MOD_SHIFT) && f.key == VK_F9 && hotkeyName(f) == L"Ctrl+Shift+F9", "hotkey: spaces and F keys");
    for (const wchar_t* bad : {L"none", L"L", L"Ctrl", L"Ctrl+LL", L"Ctrl+F99", L"Ctrl+A+B", L""})
        CHECK(!parseHotkey(bad).key, "hotkey: nonsense or a bare key gives none");
}

void testSettings() {
    wchar_t temp[MAX_PATH];
    GetTempPathW(MAX_PATH, temp);
    const std::wstring folder = std::wstring(temp) + L"keyglow-test\\", fallback = std::wstring(temp) + L"keyglow-test-2\\";
    CreateDirectoryW(folder.c_str(), nullptr);
    DeleteFileW((folder + L"s.ini").c_str());
    CHECK(writableFolder(folder, fallback, L"s.ini") == folder, "settings: next to the exe when that works");
    CHECK(writableFolder(L"C:\\no\\such\\folder\\", fallback, L"s.ini") == fallback, "settings: AppData when it does not");
    const Settings settings(folder + L"s.ini");
    CHECK(settings.get(L"mode", -1, 4) == -1, "settings: missing");
    settings.set(L"mode", 2);
    CHECK(settings.get(L"mode", -1, 4) == 2, "settings: saved");
    settings.set(L"mode", 17);
    CHECK(settings.get(L"mode", 0, 4) == 0, "settings: nonsense reads as the default");
    DeleteFileW((folder + L"s.ini").c_str());
    RemoveDirectoryW(folder.c_str());
    RemoveDirectoryW(fallback.c_str());
}

}  // namespace

void testEngine() {
    testLifecycle();
    testHotkey();
    testSettings();
    testRunsAndHandsBack();
    testStopWhileOpening();
    testNeverTwoAtOnce();
    testContention();
    testUnsafe();
    testTakenOver();
    testFailures();
    testScreenLost();
    testNoSound();
    testManyLamps();
}
