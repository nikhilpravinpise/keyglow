<p align="center">
  <img src="docs/hero.svg" alt="KeyGlow: the colours of your screen spill onto your keyboard" width="100%">
</p>

<p align="center">
  <b>Ambient lighting for a 4-zone laptop keyboard.</b><br>
  The keys take the colour of your screen, bounce to whatever is playing, or both at once.
</p>

<p align="center">
  <img alt="Windows 11" src="https://img.shields.io/badge/Windows-11-0078D4?style=for-the-badge">
  <img alt="C++20" src="https://img.shields.io/badge/C%2B%2B-20-00599C?style=for-the-badge&logo=cplusplus&logoColor=white">
  <img alt="No third party libraries" src="https://img.shields.io/badge/third--party%20libraries-none-2EA44F?style=for-the-badge">
  <img alt="MIT licence" src="https://img.shields.io/badge/licence-MIT-8A63D2?style=for-the-badge">
</p>

## ✨ Four ways to glow

| Mode | What your keys do |
|---|---|
| 🖥️ **Screen** | Each zone takes the colour of its slice of the screen, boosted so it looks rich on LEDs. Black bars are ignored. |
| 🎵 **Sound** | A kick drum slams the whole keyboard to full, then it falls back to a soft glow. Mids and highs flick the right side. |
| 🪄 **Auto** | Follows the screen. After 4 seconds of black picture it switches to sound, and back when the picture returns. |
| 🔥 **Both** | The screen picks the colours, the sound drives the brightness. A black part of the screen borrows the sound colours. |

<p align="center">
  <img src="docs/app.png" alt="The KeyGlow window: on, with four lit zones, four mode buttons and the resting colour" width="420">
</p>

## 🎛️ Controls

| Do this | To |
|---|---|
| **Turn on** / **Turn off** | Start or stop. It always opens switched off and never starts with Windows. |
| `Ctrl` + `Alt` + `L` | Toggle from anywhere, even over full-screen video. |
| Minimise | Hide to the tray. |
| Close the window | Quit. |
| **When off, leave keys** | Pick orange, white or dark for the resting keyboard. |

## ⚠️ Read this before you run it

> [!WARNING]
> HP's keyboard lighting driver has a bug: **requests that queue up behind each other can bluescreen Windows**
> (bugcheck `0x7F`). KeyGlow sends one request at a time with a pause, and backs off, then stops, when writes turn
> slow, which is what a second writer looks like. It cannot fix the driver. While it runs:
>
> - turn **Dynamic Lighting** off (Settings > Personalisation). KeyGlow refuses to start otherwise,
> - close other RGB software (OpenRGB, SignalRGB, lighting effects in HP Light Studio),
> - turn off keyboard lighting effects in games.
>
> Use it at your own risk, and never write to this keyboard from several threads or processes without
> [`src/gate.hpp`](src/gate.hpp).

> [!CAUTION]
> Sound and Both modes, and Auto when it switches to sound, flash the keyboard quickly between a dim glow and
> full brightness. Do not use them if flashing light triggers seizures or discomfort for you or anyone who can
> see your keys.

## 🚀 Quick start

You need Windows 11 and [MSYS2](https://www.msys2.org/). In its **UCRT64** shell:

```bash
pacman -S --needed git mingw-w64-ucrt-x86_64-gcc
git clone https://github.com/nikhilpravinpise/keyglow.git
cd keyglow
./build.sh test          # unit tests, then builds the app
./bin/probe.exe info     # is your keyboard supported? this only reads
./bin/KeyGlow.exe
```

The build expects MSYS2 in `C:\msys64`, the default.

### Will it work on my keyboard?

Built and tested on **one** machine: an HP HyperX OMEN 15 with 4-zone RGB. KeyGlow talks the standard
[HID LampArray](https://usb.org/sites/default/files/hut1_5.pdf) protocol and uses the first keyboard that offers
it, so others may work, but none have been tried. If `probe.exe info` lists your lamps, you have a fair chance.

## 🧠 How it works

```mermaid
flowchart LR
    A["Screen<br/>Desktop Duplication"] --> B["Shrink on the GPU<br/>96 px wide or less"]
    B --> C["One colour per zone"]
    D["Speakers<br/>WASAPI loopback"] --> E["Bass, mid and treble<br/>hit detection"]
    C --> F{"Mode"}
    E --> F
    F --> G["Gate: one request<br/>at a time"]
    G --> H[("Keyboard<br/>HID LampArray")]
```

- **Screen:** the frame is shrunk on the GPU, split into zones at the lamps' real positions, and saturated
  colours outweigh grey ones, so white subtitles do not wash out a red scene.
- **Sound:** each band is measured against its own recent quiet and loud, so quiet films swing just as far as
  loud music. Nothing is recorded.
- **Window:** KeyGlow hides its own window from the capture, so it never lights the keys with itself.

## 📏 Honest limits

- **About 7 updates a second, roughly 150 ms behind.** One write takes about 125 ms inside the keyboard's firmware.
- **Netflix in a browser with graphics acceleration on is captured as black.** Auto mode follows its sound instead.
- Sleep and resume, and full-length films, have not been properly tested.
- The KeyGlow window does not appear in your screenshots. That is the capture hiding above.

## 🗂️ Layout

| Path | What is in it |
|---|---|
| `src/` | The app: capture, audio, colour, keyboard, engine, window |
| `tests/tests.cpp` | Unit tests, no keyboard needed |
| `tests/e2e_preview.ps1` | Runs the real app end to end without touching the keyboard (covers the screen briefly, plays a tone) |
| `tools/probe.cpp` | `probe info` lists the lamps, `probe test` shows a known pattern |
| `res/` | Icon and manifest. `make_icon.py` draws the icon |

## 📄 Licence

[MIT](LICENSE). Not affiliated with or endorsed by HP, Microsoft or Netflix.
