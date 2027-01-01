// One thread does everything that matters: look at the screen (or listen), decide, write the keys.
// It is the only thread that ever touches the keyboard, and nothing here ever makes the window wait
// for it: the window asks for a stop and hears back when it has happened.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "keyboard.hpp"
#include "rgb.hpp"
#include "sources.hpp"

// Both: the screen picks the colours and the sound drives the brightness.
enum class Mode { Auto = 0, Screen = 1, Sound = 2, Both = 3 };
constexpr int kModeCount = 4;

enum class State { Off, Starting, On, Stopping };

// Everything the engine touches in the outside world.
struct EngineParts {
    std::function<std::unique_ptr<Keyboard>()> keyboard;
    std::function<std::unique_ptr<ScreenSource>()> screen;
    std::function<std::unique_ptr<AudioSource>()> audio;
    std::function<std::wstring()> unsafe;    // empty when it is safe to write; asked once a second
    std::function<bool()> lightingTakenOver;  // cheap; asked before every write
};

struct EngineOptions {
    bool blank = false;       // for tests: behave as if the picture were black, like protected video
    bool everyFrame = false;  // log every update, not only events
    std::wstring logPath;
};

struct Snapshot {
    State state = State::Off;
    bool usingSound = false, usingBoth = false;
    bool noSound = false, noScreen = false;  // there is nothing to listen to, or the screen cannot be read
    bool wrote = false;                      // colours have reached the keys in this run
    std::vector<Rgb> zones;                  // in the order of zoneX
    std::vector<float> zoneX;                // horizontal centre of each zone, 0..1
    std::wstring problem;                    // why it stopped by itself, or empty
    bool worthRetrying = false;              // the problem may pass by itself
    int delayMs = 0;                         // screen change to keys lit, recent typical
    unsigned run = 0;                        // counts starts, so each problem is dealt with once
};

class Engine {
public:
    static constexpr DWORD kQuietBeforeRelease = 2000;  // after contention, before the one last request

    Engine(HWND notify, UINT message, EngineParts parts, EngineOptions options);
    ~Engine();

    void start();                // does nothing unless the engine is off
    // Returns at once. The keys are left in the resting colour, or dark if nobody is there to see them.
    void requestStop(bool leaveDark = false);
    bool waitStopped(DWORD ms);  // true once it is off
    State state() const { return state_; }
    void setMode(Mode mode) { mode_ = static_cast<int>(mode); }
    void setOffColour(Rgb colour);
    Snapshot snapshot();
    void log(const std::string& line);

private:
    // What the thread has done to the keyboard, and so what it owes it on the way out.
    struct Hold {
        bool held = false;       // control was taken
        bool contended = false;  // someone else may be writing: send no more colours
    };

    void work();
    void drive(Keyboard& keyboard, Hold& hold);
    void handBack(Keyboard& keyboard, const Hold& hold);
    void fail(const std::wstring& problem, bool worthRetrying);
    void notify();
    bool pause(DWORD ms) { return WaitForSingleObject(stopEvent_, ms) == WAIT_OBJECT_0; }

    HWND window_;
    UINT message_;
    EngineParts parts_;
    EngineOptions options_;
    HANDLE stopEvent_, doneEvent_;
    std::thread thread_;
    std::atomic<State> state_{State::Off};
    std::atomic<int> mode_{0};
    std::atomic<bool> leaveDark_{false};
    std::mutex lock_, logLock_;
    Snapshot snapshot_;
    Rgb off_{212, 120, 0};
    FILE* log_ = nullptr;
};
