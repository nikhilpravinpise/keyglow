// Drives a HID LampArray keyboard (HID usage page 0x59) with feature reports.
// Works from a background process: no window focus, package identity or admin needed.
// Not thread safe on purpose: one thread owns the device. Every request passes through RequestGate.
#pragma once
#include <windows.h>
#include <hidsdi.h>
#include <cstdint>

#include "gate.hpp"
#include "keyboard.hpp"

struct LampInfo {
    int xMicrometres = 0;
    uint8_t redLevels = 255, greenLevels = 255, blueLevels = 255, intensityLevels = 255;
};

// The LampMultiUpdateReport: id, count, flags, 8 lamp ids (16 bit), 8 x red/green/blue/intensity.
constexpr int kLampsPerReport = 8;
constexpr size_t kMultiUpdateBytes = 3 + 2 * kLampsPerReport + 4 * kLampsPerReport;

// Fills `report` with up to 8 lamps starting at `first`.
void encodeMultiUpdate(std::vector<uint8_t>& report, uint8_t reportId, const std::vector<Rgb>& colours,
                       const std::vector<LampInfo>& lamps, int first);

// A request this slow while opening means something else is keeping the keyboard busy. Reads were
// measured at a few milliseconds; HP's slowest write takes about 125 ms.
constexpr double kOpenLimitMs = 700;

class LampDevice : public Keyboard {
public:
    ~LampDevice() override { close(); }

    bool present(std::string& error) override;
    // Opens the first LampArray whose kind is "keyboard". Sends nothing that changes the lights.
    bool open(std::string& error, const std::function<bool()>& cancelled) override;
    bool open(std::string& error) { return open(error, [] { return false; }); }
    void close() override;
    bool isOpen() const { return handle_ != INVALID_HANDLE_VALUE; }

    int lampCount() const override { return static_cast<int>(lamps_.size()); }
    float lampFraction(int lamp) const override;
    const LampInfo& lamp(int i) const { return lamps_[i]; }

    // Turns the keyboard's own effect off so that our colours show.
    bool takeControl() override { return setAutonomous(false); }
    bool release() override { return setAutonomous(true); }
    // Sets every lamp. colours.size() must equal lampCount().
    bool show(const std::vector<Rgb>& colours) override;
    double lastWriteMs() const override { return lastWriteMs_; }
    bool exclusive() const override { return exclusive_; }
    std::string describe() const override;
    double slowestRequestMs() const { return slowestMs_; }  // since open() began
    int updateSlots() const { return slots_; }              // lamps one update report can carry

private:
    std::vector<std::wstring> lampArrays() const;  // descriptor queries only
    bool openPath(const wchar_t* path, std::string& error, const std::function<bool()>& cancelled);
    int reportIdFor(USAGE collection, USAGE usage) const;
    bool newReport(int reportId, std::vector<uint8_t>& report) const;
    bool put(std::vector<uint8_t>& report, USAGE collection, USAGE usage, ULONG value) const;
    ULONG get(const std::vector<uint8_t>& report, USAGE collection, USAGE usage) const;
    bool setAutonomous(bool on);
    // The only two places that talk to the device.
    bool sendFeature(std::vector<uint8_t>& report);
    bool readFeature(std::vector<uint8_t>& report);
    bool request(const std::function<BOOL()>& call);

    RequestGate gate_;
    HANDLE handle_ = INVALID_HANDLE_VALUE;
    PHIDP_PREPARSED_DATA preparsed_ = nullptr;
    HIDP_CAPS caps_{};
    std::vector<HIDP_VALUE_CAPS> values_;
    std::vector<LampInfo> lamps_;
    int boxWidth_ = 0;
    int multiReport_ = -1, controlReport_ = -1;
    double lastWriteMs_ = 0, slowestMs_ = 0;
    DWORD minFrameMs_ = 0;
    ULONGLONG lastFrame_ = 0;
    int slots_ = 0;
    unsigned vendor_ = 0, product_ = 0;
    bool exclusive_ = false;
};
