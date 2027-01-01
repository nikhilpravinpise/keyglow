// What the engine needs from a keyboard. The real one is LampDevice; FakeKeyboard touches no hardware.
#pragma once
#include <windows.h>
#include <functional>
#include <string>
#include <vector>

#include "rgb.hpp"

class Keyboard {
public:
    virtual ~Keyboard() = default;
    // Is there a supported keyboard at all? Looks only at what Windows already knows: sends nothing.
    virtual bool present(std::string& error) = 0;
    // Gets it ready. Gives up, returning false, as soon as `cancelled` says so.
    virtual bool open(std::string& error, const std::function<bool()>& cancelled) = 0;
    virtual void close() = 0;
    virtual int lampCount() const = 0;
    // Horizontal centre of a lamp, 0 = left edge of the keyboard, 1 = right edge.
    virtual float lampFraction(int lamp) const = 0;
    virtual bool takeControl() = 0;
    virtual bool release() = 0;
    virtual bool show(const std::vector<Rgb>& colours) = 0;
    // How long the device took over the last show(), without any waiting of our own.
    virtual double lastWriteMs() const = 0;
    // True when no other program can open the keyboard while we hold it.
    virtual bool exclusive() const { return false; }
    // For the log: which device this is and how it behaved while opening.
    virtual std::string describe() const { return {}; }
};

// Behaves like the 4-zone keyboard KeyGlow was built on, including how long an update takes.
class FakeKeyboard : public Keyboard {
public:
    bool present(std::string&) override { return true; }
    bool open(std::string&, const std::function<bool()>&) override { return true; }
    void close() override {}
    int lampCount() const override { return 4; }
    float lampFraction(int lamp) const override {
        static const float x[] = {0.12f, 0.25f, 0.54f, 0.93f};
        return x[lamp];
    }
    bool takeControl() override { return true; }
    bool release() override { return true; }
    bool show(const std::vector<Rgb>&) override {
        Sleep(140);
        return true;
    }
    double lastWriteMs() const override { return 125; }
    std::string describe() const override { return "a pretend 4-zone keyboard"; }
};
