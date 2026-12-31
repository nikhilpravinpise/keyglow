// HP's keyboard lighting driver (OMENLighting.sys) crashes Windows when requests to it pile up.
// It picks up the next waiting request from inside the completion of the previous one, so every
// waiting request nests one level deeper until the kernel stack overflows (bugcheck 0x7F).
//
// So every request to the keyboard goes through this gate: one at a time across all processes,
// followed by a pause, so that nothing is ever waiting when the driver looks for more work.
#pragma once
#include <windows.h>

class RequestGate {
public:
    static constexpr DWORD kPauseMs = 15;

    explicit RequestGate(const wchar_t* name = L"Global\\KeyGlow.KeyboardRequests")
        : mutex_(CreateMutexW(nullptr, FALSE, name)) {}
    ~RequestGate() {
        if (mutex_) CloseHandle(mutex_);
    }
    RequestGate(const RequestGate&) = delete;
    RequestGate& operator=(const RequestGate&) = delete;

    // Runs one request. Returns false without running it if the gate cannot be entered.
    template <class Request>
    bool run(Request&& request) {
        if (!mutex_) return false;
        const DWORD wait = WaitForSingleObject(mutex_, 5000);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) return false;
        if (wait == WAIT_ABANDONED) Sleep(1000);  // the last owner died, maybe mid-request
        const bool ok = request();
        Sleep(kPauseMs);
        ReleaseMutex(mutex_);
        return ok;
    }

private:
    HANDLE mutex_;
};
