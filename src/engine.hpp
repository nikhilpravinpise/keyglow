// One thread does everything that matters: look at the screen (or listen), decide, write the keys.
// It is the only thread that ever touches the keyboard.
#pragma once
#include <windows.h>
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "rgb.hpp"

// Both: the screen picks the colours and the sound drives the brightness.
enum class Mode { Auto = 0, Screen = 1, Sound = 2, Both = 3 };
constexpr int kModeCount = 4;

struct EngineOptions {
    bool preview = false;      // never touch the keyboard
    bool blank = false;        // for tests: behave as if the picture were black, like protected video
    bool everyFrame = false;   // log every update, not only events
    std::wstring logPath;
};

struct Snapshot {
    bool running = false, usingSound = false, usingBoth = false;
    std::vector<Rgb> zones;    // in lamp order
    std::vector<float> lampX;
    std::wstring problem;      // why it stopped, or empty
    int delayMs = 0;           // screen change to keys lit, recent typical
};

class Engine {
public:
    Engine(HWND notify, UINT message, EngineOptions options);
    ~Engine();

    void start();
    void stop();  // returns after the keyboard write in progress has finished
    bool running() const { return running_; }
    void setMode(Mode mode) { mode_ = static_cast<int>(mode); }
    void setOffColour(Rgb colour);
    Snapshot snapshot();

private:
    void work();
    void fail(const std::wstring& problem);
    void log(const std::string& line);
    bool pause(DWORD ms) { return WaitForSingleObject(stopEvent_, ms) == WAIT_OBJECT_0; }

    HWND notify_;
    UINT message_;
    EngineOptions options_;
    HANDLE stopEvent_;
    std::thread thread_;
    std::atomic<bool> running_{false};
    std::atomic<int> mode_{0};
    std::mutex lock_;
    Snapshot state_;
    Rgb off_{212, 120, 0};
    FILE* log_ = nullptr;
};

// Empty when it is safe to write to the keyboard, otherwise what the user has to change.
std::wstring whyUnsafe();
