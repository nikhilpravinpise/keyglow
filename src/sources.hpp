// Where colours come from: the screen and the speakers. The engine only knows these, so tests can
// stand in for both.
#pragma once
#include <windows.h>
#include <vector>

#include "colour.hpp"
#include "rgb.hpp"

class ScreenSource {
public:
    enum class Result { NewFrame, NoChange, Unavailable };

    struct Frame {
        Image image;                    // valid until the next call
        bool protectedContent = false;  // Windows blanked copy-protected video
        LONGLONG presentTime = 0;       // QueryPerformanceCounter ticks
    };

    virtual ~ScreenSource() = default;
    // Waits up to timeoutMs for the screen to change.
    virtual Result next(Frame& frame, int timeoutMs) = 0;
};

class AudioSource {
public:
    virtual ~AudioSource() = default;
    // Colours for what has played since the previous call, bass on the left. Always `zones` of them:
    // with nothing to listen to they are the soft glow.
    virtual std::vector<Rgb> colours(int zones) = 0;
    // False while there is no sound device that can be listened to.
    virtual bool available() const = 0;
};
