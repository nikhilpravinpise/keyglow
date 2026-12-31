// Netflix in a browser is captured as a black picture (sometimes with subtitles on it), with or
// without Windows saying so. Decides when to listen to the sound instead. Windows' "protected content
// was masked" flag comes and goes from frame to frame, and can be about a tiny window, so it only
// counts while the picture really is black.
#pragma once

class HiddenPicture {
public:
    static constexpr unsigned long long kBlackFor = 4000, kBackAfter = 1000;

    // `dark`: the latest picture is almost entirely black. `masked`: Windows blanked something in it.
    bool update(bool dark, bool masked, unsigned long long nowMs) {
        if (dark != dark_) {
            dark_ = dark;
            since_ = nowMs;
        }
        if (!hidden_ && dark_ && (masked || nowMs - since_ >= kBlackFor)) hidden_ = true;
        if (hidden_ && !dark_ && nowMs - since_ >= kBackAfter) hidden_ = false;
        return hidden_;
    }

private:
    bool dark_ = false, hidden_ = false;
    unsigned long long since_ = 0;
};
