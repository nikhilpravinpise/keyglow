// No keyboard is touched by these tests.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "../src/colour.hpp"
#include "../src/contention.hpp"
#include "../src/gate.hpp"
#include "../src/hidden.hpp"
#include "../src/lamp.hpp"
#include "../src/safety.hpp"
#include "../src/sound.hpp"

#include "check.hpp"

void testEngine();  // engine_tests.cpp

// ------------------------------------------------------------------ gate
// Each request claims a shared flag; a second claim while it is held means two requests overlapped.
static volatile LONG* sharedCounters() {
    HANDLE map = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 64, L"Local\\KeyGlowTest.Shared");
    return static_cast<volatile LONG*>(MapViewOfFile(map, FILE_MAP_ALL_ACCESS, 0, 0, 64));
}

// System-wide microseconds (wraps after 35 minutes, which the subtraction below tolerates).
static LONG microseconds() {
    LARGE_INTEGER frequency, now;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&now);
    return static_cast<LONG>(now.QuadPart * 1000000 / frequency.QuadPart);
}

static int gateWorker() {
    volatile LONG* shared = sharedCounters();
    auto hammer = [shared] {
        RequestGate gate(L"Local\\KeyGlowTest.Gate");
        for (int i = 0; i < 6; ++i)
            gate.run([shared] {
                const LONG now = microseconds();
                if (InterlockedCompareExchange(&shared[0], 1, 0) != 0) InterlockedIncrement(&shared[1]);
                const LONG last = shared[2];
                // Sleep can end a little early, so allow 2 ms under the pause.
                if (last && now - last < static_cast<LONG>(RequestGate::kPauseMs - 2) * 1000)
                    InterlockedIncrement(&shared[3]);
                Sleep(2);
                InterlockedExchange(&shared[2], microseconds());
                InterlockedExchange(&shared[0], 0);
                InterlockedIncrement(&shared[4]);
                return true;
            });
    };
    std::vector<std::thread> threads;
    for (int i = 0; i < 4; ++i) threads.emplace_back(hammer);
    for (auto& t : threads) t.join();
    return 0;
}

static void testGate(const char* self) {
    volatile LONG* shared = sharedCounters();
    for (int i = 0; i < 16; ++i) shared[i] = 0;
    std::vector<HANDLE> children;
    for (int i = 0; i < 2; ++i) {
        std::string command = std::string("\"") + self + "\" --gate-worker";
        STARTUPINFOA si{};
        si.cb = sizeof(si);
        PROCESS_INFORMATION pi{};
        if (CreateProcessA(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
            CloseHandle(pi.hThread);
            children.push_back(pi.hProcess);
        }
    }
    CHECK(children.size() == 2, "gate: helper processes start");
    gateWorker();
    WaitForMultipleObjects((DWORD)children.size(), children.data(), TRUE, 30000);
    CHECK(shared[4] == 72, "gate: all 72 requests ran");
    CHECK(shared[1] == 0, "gate: never two requests at once, across threads and processes");
    CHECK(shared[3] == 0, "gate: a pause separates consecutive requests");
}

// ------------------------------------------------------------------ report layout
static void testReport() {
    std::vector<uint8_t> report(51, 0xEE);
    std::vector<LampInfo> lamps(4);
    encodeMultiUpdate(report, 4, {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}, {10, 11, 12}}, lamps, 0);
    CHECK(report[0] == 4 && report[1] == 4 && report[2] == 1, "report: id, count, complete flag");
    CHECK(report[3] == 0 && report[5] == 1 && report[7] == 2 && report[9] == 3, "report: lamp ids");
    CHECK(report[19] == 1 && report[20] == 2 && report[21] == 3 && report[22] == 255, "report: first lamp channels");
    CHECK(report[31] == 10 && report[34] == 255 && report[35] == 0, "report: last lamp, rest empty");
    lamps[0].intensityLevels = 100;
    encodeMultiUpdate(report, 4, {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}, {10, 11, 12}}, lamps, 0);
    CHECK(report[22] == 100 && report[26] == 255, "report: each lamp's own full intensity");
}

// ------------------------------------------------------------------ colour
struct Picture {
    int w = 80, h = 50;
    std::vector<uint8_t> data = std::vector<uint8_t>(80 * 50 * 4, 0);
    void fill(int left, int top, int right, int bottom, int r, int g, int b) {
        for (int y = top; y < bottom; ++y)
            for (int x = left; x < right; ++x) {
                uint8_t* p = &data[(y * w + x) * 4];
                p[0] = (uint8_t)b, p[1] = (uint8_t)g, p[2] = (uint8_t)r;
            }
    }
    std::vector<Rgb> zones() const {
        return zoneColours(Image{w, h, w * 4, data.data()}, {0.12f, 0.25f, 0.54f, 0.93f});
    }
};

static bool about(Rgb c, int r, int g, int b, int slack = 6) {
    return std::abs(c.r - r) <= slack && std::abs(c.g - g) <= slack && std::abs(c.b - b) <= slack;
}

static void testColour() {
    Picture p;
    p.fill(0, 0, 80, 50, 200, 0, 0);
    for (const Rgb& c : p.zones()) CHECK(about(c, 255, 0, 0), "colour: red screen lights every zone full red");
    p.fill(0, 0, 80, 50, 0, 0, 90);
    for (const Rgb& c : p.zones()) CHECK(about(c, 0, 0, 255), "colour: a dim blue screen still gives full brightness");
    p.fill(0, 0, 80, 50, 255, 255, 255);
    for (const Rgb& c : p.zones()) CHECK(about(c, 255, 255, 255), "colour: white screen gives white");
    p.fill(0, 0, 80, 50, 0, 0, 0);
    for (const Rgb& c : p.zones()) CHECK(about(c, 0, 0, 0, 0), "colour: black screen turns the keys off");
    p.fill(0, 0, 40, 50, 255, 0, 0);
    p.fill(40, 0, 80, 50, 0, 0, 255);
    CHECK(about(p.zones()[0], 255, 0, 0) && about(p.zones()[1], 255, 0, 0), "colour: left zones follow the left side");
    CHECK(about(p.zones()[3], 0, 0, 255), "colour: right zone follows the right side");

    Picture film;  // black bars above, below and at both sides
    film.fill(8, 8, 72, 42, 0, 180, 0);
    for (const Rgb& c : film.zones()) CHECK(about(c, 0, 255, 0), "colour: black bars are ignored");

    Picture subtitle;
    subtitle.fill(0, 0, 80, 50, 150, 20, 20);
    subtitle.fill(20, 40, 60, 46, 255, 255, 255);
    const Rgb mid = subtitle.zones()[2];
    CHECK(mid.r == 255 && mid.g < 60 && mid.b < 60, "colour: white subtitles do not wash out a red scene");
}

// ------------------------------------------------------------------ sound and contention
constexpr int kRate = 48000;

static float tone(int i, float hz) { return std::sin(6.2831853f * hz * i / kRate); }

static std::vector<Rgb> hear(SoundColours& sound, const std::vector<float>& samples) {
    sound.feed(samples.data(), (int)samples.size());
    return sound.take(4, (float)samples.size() / kRate);
}

static int brightness(Rgb c) { return std::max({c.r, c.g, c.b}); }

// Between hits the keys keep a soft glow, about an eighth of full, and never go out.
static bool glowing(int level) { return level >= 25 && level <= 45; }

// Film music: a kick drum every half second over a sustained pad, with hi-hats every eighth of a second.
static std::vector<float> music(int samples, float volume) {
    std::vector<float> out(samples);
    unsigned noise = 1;
    for (int i = 0; i < samples; ++i) {
        const float kick = 0.6f * tone(i, 70) * std::exp(-(i % (kRate / 2)) / (0.06f * kRate));
        const float pad = 0.08f * tone(i, 80) + 0.1f * tone(i, 300);
        noise = noise * 1103515245u + 12345u;
        const float hat = i % (kRate / 8) < kRate / 50 ? 0.15f * ((int)(noise >> 16 & 0x7fff) - 16384) / 16384 : 0;
        out[i] = volume * (kick + pad + hat);
    }
    return out;
}

// Plays eight seconds to the keys in pieces the size the engine takes them, and checks the last six.
static void checkBounce(float volume, int milliseconds, const char* what) {
    const std::vector<float> samples = music(8 * kRate, volume);
    SoundColours sound(kRate);
    const int piece = kRate * milliseconds / 1000;
    int high[4] = {0, 0, 0, 0}, low[4] = {255, 255, 255, 255}, jumps = 0;
    bool down = true;
    for (int at = 0; at + piece <= (int)samples.size(); at += piece) {
        const auto zones = hear(sound, std::vector<float>(samples.begin() + at, samples.begin() + at + piece));
        if (at < 2 * kRate) continue;
        for (int z = 0; z < 4; ++z) {
            high[z] = std::max(high[z], brightness(zones[z]));
            low[z] = std::min(low[z], brightness(zones[z]));
        }
        if (down && brightness(zones[0]) >= 200) ++jumps, down = false;
        if (brightness(zones[0]) <= 60) down = true;
    }
    bool full = true;
    for (int z = 0; z < 4; ++z) full = full && high[z] >= 250 && glowing(low[z]);
    if (!full || jumps < 11)
        std::printf("  %s: high %d %d %d %d, low %d %d %d %d, %d jumps\n", what, high[0], high[1], high[2], high[3],
                    low[0], low[1], low[2], low[3], jumps);
    CHECK(full, what);
    CHECK(jumps >= 11, what);  // twelve beats in those six seconds
}

static void testSound() {
    SoundColours sound(kRate);
    std::vector<float> samples(4800, 0.0f);
    for (const Rgb& c : hear(sound, samples)) CHECK(glowing(brightness(c)), "sound: silence keeps a soft glow");
    for (int i = 0; i < 4800; ++i) samples[i] = 0.5f * tone(i, 80);
    for (const Rgb& c : hear(sound, samples)) CHECK(brightness(c) >= 250, "sound: a bass hit lights every zone fully");

    SoundColours treble(kRate);
    for (int i = 0; i < 4800; ++i) samples[i] = 0.3f * tone(i, 6000);
    const auto high = hear(treble, samples);
    CHECK(brightness(high[3]) >= 250 && glowing(brightness(high[0])), "sound: a treble hit lights the right, not the left");

    checkBounce(1.0f, 140, "sound: music swings every zone between full and dark on each beat");
    checkBounce(0.01f, 140, "sound: so does very quiet music");
    checkBounce(1.0f, 30, "sound: and music taken in short pieces");

    SoundColours steady(kRate);
    int least = 255, most = 0;
    for (int n = 0; n < 90; ++n) {  // nine seconds
        for (int i = 0; i < 4800; ++i) samples[i] = 0.2f * tone(n * 4800 + i, 220);
        const int level = brightness(hear(steady, samples)[1]);
        if (n >= 70) least = std::min(least, level), most = std::max(most, level);
    }
    CHECK(least >= 40 && most <= 120 && most - least <= 8, "sound: a steady tone settles to an even, slightly brighter glow");

    std::fill(samples.begin(), samples.end(), 0.0f);
    hear(steady, samples), hear(steady, samples), hear(steady, samples);
    for (const Rgb& c : steady.take(4, 0.1f)) CHECK(glowing(brightness(c)), "sound: back to the soft glow when the sound stops");

    SoundColours hushed(kRate);  // a film played very quietly, or turned down by Windows
    for (int i = 0; i < 4800; ++i) samples[i] = 0.001f * tone(i, 80);
    CHECK(brightness(hear(hushed, samples)[0]) >= 250, "sound: very quiet sound still hits full");
}

// Both mode: the screen picks the colour, the sound picks the brightness.
static void testPulse() {
    CHECK((about(pulseColour(Rgb{255, 0, 0}, Rgb{0, 255, 0}), 255, 0, 0, 0)), "both: a hit shows the screen colour at full");
    CHECK((about(pulseColour(Rgb{200, 100, 0}, Rgb{0, 0, 31}), 31, 16, 0, 1)), "both: between hits it glows in the screen colour");
    CHECK((about(pulseColour(Rgb{60, 0, 0}, Rgb{0, 255, 0}), 255, 0, 0, 0)), "both: a dim scene still hits full");
    CHECK((pulseColour({0, 0, 0}, {0, 0, 31}) == Rgb{0, 0, 31}), "both: a black scene keeps the sound's colour and glow");
    CHECK((pulseColour({10, 4, 2}, {0, 255, 0}) == Rgb{0, 255, 0}), "both: so does a nearly black one");
}

static void testContention() {
    using Verdict = ContentionWatch::Verdict;
    ContentionWatch watch;
    CHECK(watch.check(1130, true, 0) == Verdict::Fine, "contention: the driver's slow first write is expected");
    bool fine = true;
    for (int i = 0; i < 40; ++i) fine = watch.check(125 + i % 3, false, 1000 + i * 140) == Verdict::Fine && fine;
    CHECK(fine, "contention: normal writes pass");

    ContentionWatch busy;  // someone else is writing from the very start
    CHECK(busy.check(250, false, 0) == Verdict::BackOff, "contention: the first slow write backs off at once");
    CHECK(busy.check(250, false, 2000) == Verdict::BackOff, "contention: and again");
    CHECK(busy.check(250, false, 4000) == Verdict::Stop, "contention: the third within a minute stops");
    CHECK(busy.check(250, false, 200000) == Verdict::BackOff, "contention: old strikes are forgotten");
    ContentionWatch first;
    CHECK(first.check(2400, true, 0) == Verdict::BackOff, "contention: a far too slow first write backs off");
}

static void testHidden() {
    Picture netflix;  // black with a line of white subtitles
    netflix.fill(20, 40, 60, 43, 255, 255, 255);
    CHECK(mostlyBlack(Image{netflix.w, netflix.h, netflix.w * 4, netflix.data.data()}),
          "hidden: subtitles on black still count as black");
    Picture dim;
    dim.fill(0, 0, 80, 50, 40, 30, 30);
    CHECK(!mostlyBlack(Image{dim.w, dim.h, dim.w * 4, dim.data.data()}), "hidden: a dim scene is not black");

    HiddenPicture picture;
    CHECK(!picture.update(true, 10000) && !picture.update(true, 13000), "hidden: a short black cut is ignored");
    CHECK(picture.update(true, 14100), "hidden: four seconds of black listens instead");
    CHECK(picture.update(false, 15000) && picture.update(true, 15500), "hidden: one bright flash does not switch back");
    CHECK(picture.update(false, 16000) && !picture.update(false, 17100), "hidden: a second of picture switches back");
}

// A rotated screen is captured unrotated; left and right must be put back where the viewer sees them.
static void testRotated() {
    // 2 x 1: a red pixel on the left, a blue one on the right.
    const uint8_t pixels[] = {0, 0, 255, 255, 255, 0, 0, 255};
    const Image image{2, 1, 8, pixels};
    std::vector<uint8_t> storage;
    const auto red = [](const Image& i, int x, int y) { return i.bgra[y * i.stride + x * 4 + 2] == 255; };
    CHECK(rotated(image, 0, storage).bgra == pixels, "rotation: none leaves it alone");
    Image r = rotated(image, 1, storage);
    CHECK(r.width == 1 && r.height == 2 && red(r, 0, 0) && !red(r, 0, 1), "rotation: a quarter turn puts left on top");
    r = rotated(image, 2, storage);
    CHECK(r.width == 2 && r.height == 1 && !red(r, 0, 0) && red(r, 1, 0), "rotation: upside down swaps the sides");
    r = rotated(image, 3, storage);
    CHECK(r.width == 1 && r.height == 2 && !red(r, 0, 0) && red(r, 0, 1), "rotation: three quarters puts left below");
}

static void testSafety() {
    const wchar_t* key = L"Software\\KeyGlowTest";
    RegDeleteKeyW(HKEY_CURRENT_USER, key);
    CHECK(dynamicLightingOn(key), "safety: a missing setting counts as on");
    for (DWORD value : {1u, 0u}) {
        RegSetKeyValueW(HKEY_CURRENT_USER, key, L"AmbientLightingEnabled", REG_DWORD, &value, sizeof(value));
        CHECK(dynamicLightingOn(key) == (value != 0), "safety: the Dynamic Lighting switch is read");
    }
    RegDeleteKeyW(HKEY_CURRENT_USER, key);
}

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    if (argc > 1 && !std::strcmp(argv[1], "--gate-worker")) return gateWorker();
    testGate(argv[0]);
    testReport();
    testColour();
    testSound();
    testPulse();
    testContention();
    testHidden();
    testSafety();
    testRotated();
    testEngine();
    std::printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
    return failures ? 1 : 0;
}
