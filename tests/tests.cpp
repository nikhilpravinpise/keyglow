// No keyboard is touched by these tests.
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

static int failures = 0;
#define CHECK(condition, what)              \
    do {                                    \
        if (!(condition)) {                 \
            ++failures;                     \
            std::printf("FAIL %s\n", what); \
        }                                   \
    } while (0)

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
    lamps[0].intensityLevels = 1;
    encodeMultiUpdate(report, 4, {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}, {10, 11, 12}}, lamps, 0);
    CHECK(report[22] == 255, "report: full intensity even if the lamp reports one level");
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
static void testSound() {
    SoundColours sound(48000);
    std::vector<float> quiet(4800, 0.0f), tone(4800);
    sound.feed(quiet.data(), (int)quiet.size());
    for (const Rgb& c : sound.take(4)) CHECK(about(c, 0, 0, 0, 0), "sound: silence is dark");
    for (int i = 0; i < 4800; ++i) tone[i] = 0.5f * std::sin(6.2831853f * 80 * i / 48000);
    sound.feed(tone.data(), (int)tone.size());
    const auto zones = sound.take(4);
    const int left = zones[0].r + zones[0].g + zones[0].b, right = zones[3].r + zones[3].g + zones[3].b;
    CHECK(left >= 200 && left > right, "sound: bass lights the left side most");

    SoundColours hushed(48000);  // a film played very quietly, or turned down by Windows
    for (int i = 0; i < 4800; ++i) tone[i] = 0.001f * std::sin(6.2831853f * 80 * i / 48000);
    hushed.feed(tone.data(), (int)tone.size());
    CHECK(hushed.take(4)[0] != Rgb{}, "sound: very quiet sound still lights the keys");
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

    HiddenPicture flicker;  // Windows reports masked content on some frames and not on others
    bool switched = false;
    for (int i = 0; i < 60; ++i) switched = flicker.update(false, i % 2 == 0, 10000 + i * 150) || switched;
    CHECK(!switched, "hidden: a flickering protected flag never leaves a visible picture");
    HiddenPicture masked;
    CHECK(masked.update(true, true, 10000), "hidden: black and masked listens at once");
    CHECK(masked.update(true, false, 10150), "hidden: and stays while black");

    HiddenPicture picture;
    CHECK(!picture.update(true, false, 10000) && !picture.update(true, false, 13000), "hidden: a short black cut is ignored");
    CHECK(picture.update(true, false, 14100), "hidden: four seconds of black listens instead");
    CHECK(picture.update(false, false, 15000) && picture.update(true, false, 15500), "hidden: one bright flash does not switch back");
    CHECK(picture.update(false, false, 16000) && !picture.update(false, false, 17100), "hidden: a second of picture switches back");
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
    testContention();
    testHidden();
    testSafety();
    std::printf(failures ? "%d FAILED\n" : "all tests passed\n", failures);
    return failures ? 1 : 0;
}
