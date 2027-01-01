// Decides whether the lights should be running. Only the user can ask for them; Windows can hold them
// back for a while (asleep, display off, another user at the screen); a failure withdraws the request.
// Every event ends in the same question, shouldRun(), so no event can start something another forbade.
#pragma once

class Lifecycle {
public:
    static constexpr int kRetriesAfterWake = 3;  // the keyboard can be slow to come back

    bool wanted() const { return wanted_; }
    bool suspended() const { return suspended_; }
    bool settling() const { return settling_; }  // just woke: wait a moment before touching the keyboard
    bool displayOff() const { return displayOff_; }
    bool away() const { return away_; }
    bool shouldRun() const { return wanted_ && !suspended_ && !settling_ && !displayOff_ && !away_; }

    void want(bool on) {
        wanted_ = on;
        settling_ = false;
        retries_ = 0;
    }
    void suspend() {
        suspended_ = true;
        settling_ = false;
    }
    // Waking up (from sleep, or the display coming back) returns true if the caller should call
    // settled() after a short wait.
    bool resume() {
        if (!suspended_) return false;  // Windows can announce a wake twice
        suspended_ = false;
        return settle();
    }
    bool display(bool on) {
        const bool woke = on && displayOff_;
        displayOff_ = !on;
        return woke && settle();
    }
    void settled() { settling_ = false; }
    void session(bool here) { away_ = !here; }
    // The lights are running: whatever was being retried has worked.
    void ran() { retries_ = 0; }
    // The engine stopped by itself. Returns true if it will be tried again after settling;
    // otherwise the request is withdrawn, so nothing restarts without the user.
    bool failed(bool worthRetrying) {
        if (worthRetrying && wanted_ && retries_ > 0) {
            --retries_;
            settling_ = true;
            return true;
        }
        want(false);
        return false;
    }

private:
    bool settle() {
        if (!wanted_) return false;
        settling_ = true;
        retries_ = kRetriesAfterWake;
        return true;
    }

    bool wanted_ = false, suspended_ = false, settling_ = false, displayOff_ = false, away_ = false;
    int retries_ = 0;
};
