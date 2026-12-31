// Netflix in a browser is captured as a black picture (sometimes with subtitles on it). Decides when
// the picture has been black long enough to listen to the sound instead. Windows' "protected content
// was masked" flag is no use here: it comes and goes from frame to frame, and hiding KeyGlow's own
// window from the capture sets it too.
#pragma once

class HiddenPicture {
public:
    static constexpr unsigned long long kBlackFor = 4000, kBackAfter = 1000;

    // `dark`: the latest picture is almost entirely black.
    bool update(bool dark, unsigned long long nowMs) {
        if (dark != dark_) {
            dark_ = dark;
            since_ = nowMs;
        }
        if (!hidden_ && dark_ && nowMs - since_ >= kBlackFor) hidden_ = true;
        if (hidden_ && !dark_ && nowMs - since_ >= kBackAfter) hidden_ = false;
        return hidden_;
    }

private:
    bool dark_ = false, hidden_ = false;
    unsigned long long since_ = 0;
};
