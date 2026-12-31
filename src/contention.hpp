// Notices when some other program is writing to the keyboard at the same time: our updates then
// have to wait for theirs and take much longer. Piled-up requests are what crash the driver.
#pragma once
#include <algorithm>
#include <deque>
#include <vector>

class ContentionWatch {
public:
    // Call with how long each update took. True means: stop writing for a moment.
    bool slow(double milliseconds) {
        if (recent_.size() >= 8) {
            std::vector<double> sorted(recent_.begin(), recent_.end());
            std::sort(sorted.begin(), sorted.end());
            const double usual = sorted[sorted.size() / 2];
            if (milliseconds > usual * 1.6 && milliseconds > usual + 60) {
                if (++streak_ >= 2) {
                    streak_ = 0;
                    return true;
                }
                return false;
            }
        }
        streak_ = 0;
        recent_.push_back(milliseconds);
        if (recent_.size() > 32) recent_.pop_front();
        return false;
    }

private:
    std::deque<double> recent_;
    int streak_ = 0;
};
