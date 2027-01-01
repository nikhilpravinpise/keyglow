// probe info : list the lamps (changes nothing)
// probe test : show a known pattern from the background, then leave the keys warm orange
// There is deliberately no speed or stress mode: see gate.hpp.
#include <cstdio>
#include <cstring>

#include "../src/lamp.hpp"
#include "../src/safety.hpp"

int main(int argc, char** argv) {
    setvbuf(stdout, nullptr, _IONBF, 0);
    const bool test = argc > 1 && !std::strcmp(argv[1], "test");
    if (dynamicLightingOn()) {
        std::printf("Turn Dynamic Lighting off first (Settings > Personalisation): two programs talking to\n"
                    "this keyboard at once can crash Windows.\n");
        return 1;
    }
    LampDevice keyboard;
    std::string error;
    if (!keyboard.open(error)) {
        std::printf("error: %s\n", error.c_str());
        return 1;
    }
    std::printf("keyboard %s\n", keyboard.exclusive() ? "held exclusively" : "shared with another program");
    std::printf("%s, %d lamps per update\n", keyboard.describe().c_str(), keyboard.updateSlots());
    const int n = keyboard.lampCount();
    for (int i = 0; i < n; ++i) {
        const LampInfo& l = keyboard.lamp(i);
        std::printf("lamp %d at %.2f, levels r%u g%u b%u i%u\n", i, keyboard.lampFraction(i), l.redLevels,
                    l.greenLevels, l.blueLevels, l.intensityLevels);
    }
    if (!test) return 0;
    if (MessageBoxW(nullptr,
                    L"Look at your keyboard after you click OK.\n\n"
                    L"First 6 seconds: every key RED.\n"
                    L"Next 12 seconds, left to right: RED, GREEN, BLUE, YELLOW.\n"
                    L"Then: orange.",
                    L"KeyGlow keyboard test", MB_OKCANCEL | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND) != IDOK)
        return 0;

    if (!keyboard.takeControl()) {
        std::printf("error: could not take control\n");
        return 1;
    }
    bool ok = keyboard.show(std::vector<Rgb>(n, Rgb{255, 0, 0}));
    std::printf("all red: %s\n", ok ? "sent" : "FAILED");
    if (ok) {
        Sleep(6000);
        const Rgb order[] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}};
        std::vector<Rgb> pattern;
        for (int i = 0; i < n; ++i) pattern.push_back(order[i % 4]);
        ok = keyboard.show(pattern);
        std::printf("red green blue yellow: %s (%.0f ms)\n", ok ? "sent" : "FAILED", keyboard.lastWriteMs());
        Sleep(12000);
        ok = keyboard.show(std::vector<Rgb>(n, Rgb{212, 120, 0})) && ok;
    }
    keyboard.release();
    return ok ? 0 : 1;
}
