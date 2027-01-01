<p align="center">
  <img src="docs/hero.svg" alt="KeyGlow: the colours of your screen spill onto your keyboard" width="100%">
</p>

KeyGlow is a small Windows 11 app that lights a 4-zone laptop keyboard from what is on your screen, from what
is coming out of your speakers, or both. It is plain C++, needs no admin rights and has no third-party
libraries.

**[Download KeyGlow.exe](https://github.com/nikhilpravinpise/keyglow/releases/latest/download/KeyGlow.exe)**
(one file, nothing to install). Read [Before you run it](#before-you-run-it) first.

## Modes

| Mode | What the keys do |
|---|---|
| **Screen** | Each zone takes the colour of its part of the main screen. Black bars are ignored, and a black picture turns the keys off. |
| **Sound** | The whole keyboard jumps to full on a bass hit, then falls back to a soft glow. Mids and highs flick the right side. |
| **Both** | The screen picks the colours and the sound drives the brightness. A black part of the screen uses the sound colours. |
| **Auto** | Follows the screen. After 4 seconds of black picture it switches to sound, and back when the picture returns. |

<p align="center">
  <img src="docs/app.png" alt="The KeyGlow window: on, with four lit zones, four mode buttons and the resting colour" width="420">
</p>

## Controls

| Action | Result |
|---|---|
| **Turn on** / **Turn off**, `Space` or `Enter` | Starts or stops. KeyGlow always opens switched off and never starts with Windows. |
| `Ctrl` + `Alt` + `L` | The same from anywhere, including over full-screen video. |
| `1` `2` `3` `4` | Auto, Screen, Sound, Both. |
| `Tab` and arrow keys | Move between the controls. Screen readers announce each one. |
| `Esc` or minimise | Hides to the tray. Click the tray icon to bring the window back. |
| Close the window | Quits, after handing the keyboard back. |
| **When off, leave keys** | Orange, white or dark, applied each time KeyGlow turns off. |

While it is on, KeyGlow stops by itself and leaves the keys dark when the computer sleeps, the display turns
off or another user takes the screen, and carries on afterwards. When the screen cannot be read, as on the
lock screen or an admin prompt, the keys show the resting colour. If something goes wrong it stops, says why in
the window and in a notification, and stays off until you turn it on again.

Settings are kept in `keyglow.ini` and a short event log in `keyglow.log`, next to the exe, or in
`%LOCALAPPDATA%\KeyGlow` if that folder cannot be written. To use another shortcut, add a line such as
`hotkey=Ctrl+Shift+F9` (or `hotkey=none`) under `[keyglow]` in `keyglow.ini` and reopen KeyGlow. On keyboard layouts where
`AltGr` + `L` types a letter of its own, such as Polish, the shortcut is `Ctrl` + `Alt` + `F10` instead.

## Before you run it

> [!WARNING]
> **HP's keyboard lighting driver can bluescreen Windows** (bugcheck `0x7F`) when requests to it queue up.
> KeyGlow sends one request at a time with a pause, and backs off, then stops, when writes turn slow, which is
> what a second program writing looks like. It cannot fix the driver, so while it runs:
>
> - turn **Dynamic Lighting** off in Settings > Personalisation (KeyGlow will not start otherwise),
> - close other RGB software (OpenRGB, SignalRGB, lighting effects in HP Light Studio),
> - turn off keyboard lighting effects in games.
>
> Use it at your own risk.
>
> **Flashing light:** Sound and Both modes, and Auto when it switches to sound, flash the keyboard quickly. Do
> not use them if flashing light triggers seizures or discomfort for anyone who can see your keys.

The exe is not code signed, so Windows SmartScreen may stop it the first time. Choose **More info**, then
**Run anyway**, or build it yourself.

## Compatibility

Built and tested on one machine, an HP HyperX OMEN 15 with 4-zone RGB, on Windows 11. KeyGlow uses the
standard [HID LampArray](https://usb.org/sites/default/files/hut1_5.pdf) protocol and takes the first keyboard
that offers it with eight lamps to an update. A keyboard with more than eight lamps is lit as four zones from
left to right. Other keyboards may work, but none have been tried.

## Build from source

Install [MSYS2](https://www.msys2.org/) in its default folder, `C:\msys64`, then in its **UCRT64** shell:

```bash
pacman -S --needed git mingw-w64-ucrt-x86_64-gcc
git clone https://github.com/nikhilpravinpise/keyglow.git
cd keyglow
./build.sh test          # unit tests, then the app
./bin/probe.exe info     # lists your keyboard's lamps; changes nothing
./bin/KeyGlow.exe
```

The unit tests use pretend hardware and run on every push to `main` and every pull request. Two more scripts run the real app end to end with
`--preview`, which never touches the keyboard and can run beside your own copy:

- `tests/e2e_lifecycle.ps1` sends it what Windows would on sleep, user switching and quitting. It is silent.
- `tests/e2e_preview.ps1` checks screen and sound colours. It covers the screen for about 20 seconds and plays
  a test tone.

## How it works

<p align="center">
  <img src="docs/flow.svg" alt="Screen and speakers each become one colour per zone, the mode picks or mixes them, and a gate sends one request at a time to the keyboard" width="100%">
</p>

- **Screen:** each frame is shrunk on the GPU and split into zones at the lamps' real positions. Saturated
  colours count for more than grey ones, so white subtitles do not wash out a red scene.
- **Sound:** each band is measured against its own recent quiet and loud, so quiet films swing as far as loud
  music. Nothing is recorded.
- **Keyboard:** every request goes through [one gate](src/gate.hpp), one at a time. Never write to this
  keyboard from several threads or processes without it.

KeyGlow hides its own window from screen capture, so it does not light the keys with itself. That also keeps
the window out of your screenshots.

## If something is wrong

| The window says | What to do |
|---|---|
| Turn off Dynamic Lighting first | Settings > Personalisation > Dynamic Lighting, switch it off. |
| No supported lighting keyboard was found | This PC's keyboard does not offer HID LampArray. KeyGlow cannot drive it. |
| Another program seems to be writing to the keyboard | Close other lighting software and game lighting effects, then turn KeyGlow on again. |
| No sound device to listen to | Connect or enable a playback device. The keys glow softly meanwhile. |
| Cannot read the screen | Normal on the lock screen. If it stays, restart KeyGlow and check the log. |

To remove KeyGlow, quit it and delete the exe, `keyglow.ini` and `keyglow.log` (and `%LOCALAPPDATA%\KeyGlow`
if it exists). It changes nothing else on the PC. Turn Dynamic Lighting back on if you want it.

## Limits

- About 7 updates a second, roughly 150 ms behind the screen. One write takes about 125 ms on the tested
  keyboard.
- Netflix in a browser with graphics acceleration on is captured as black, so its picture colours cannot be
  read. Auto follows its sound instead.
- Sleep and user switching are tested by sending the app the messages Windows would; a real sleep and a
  full-length film have not been properly tested.

## Licence

[MIT](LICENSE). Not affiliated with or endorsed by HP, Microsoft or Netflix.
