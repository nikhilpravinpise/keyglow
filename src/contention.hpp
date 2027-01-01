// A write normally takes about 125 ms (a call into the BIOS). One that takes much longer was
// probably queued behind another program's request, and requests queued back to back are what
// crash the driver. So a slow write makes us hold back at once, and the third within a minute stops us.
#pragma once
#include <deque>

class ContentionWatch {
public:
    static constexpr double kLimitMs = 210;
    static constexpr double kFirstLimitMs = 1500;  // HP's driver waits 1 s before the first write
    static constexpr unsigned long long kMemoryMs = 60000;
    static constexpr int kStrikes = 3;

    enum class Verdict { Fine, BackOff, Stop };

    Verdict check(double milliseconds, bool firstWrite, unsigned long long nowMs) {
        while (!slow_.empty() && nowMs - slow_.front() > kMemoryMs) slow_.pop_front();
        if (milliseconds <= (firstWrite ? kFirstLimitMs : kLimitMs)) return Verdict::Fine;
        slow_.push_back(nowMs);
        return static_cast<int>(slow_.size()) >= kStrikes ? Verdict::Stop : Verdict::BackOff;
    }

private:
    std::deque<unsigned long long> slow_;
};
