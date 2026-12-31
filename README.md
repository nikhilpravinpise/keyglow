# KeyGlow

The keyboard of this laptop (HP HyperX OMEN 15, 4 zones) takes the colours of the screen.
It is off until you turn it on, and it never starts by itself.

- **Turn on or off:** the button, or `Ctrl+Alt+L` anywhere. Minimise to keep it in the tray; close to quit.
- **Auto:** follows the screen. After 4 seconds of black picture (Netflix in a browser is captured as
  black) it follows the sound instead. **Screen** and **Sound** force one of the two.
- **Speed:** about 7 to 8 updates a second, roughly 150 ms behind the screen. That is the keyboard's own limit:
  one update takes about 125 ms inside HP's firmware.

## Keep it safe

HP's lighting driver has a bug: requests that queue up behind each other overflow the kernel stack and
bluescreen Windows (bugcheck 0x7F, seen on 2027-01-01). KeyGlow sends one request at a time with a pause
and stops at the first sign of another writer. It cannot fix the driver, so while it runs:

- keep Windows **Dynamic Lighting** off (KeyGlow refuses to start otherwise),
- do not run other RGB software (OpenRGB, SignalRGB, effects in HP Light Studio),
- turn off keyboard lighting effects in games that support Dynamic Lighting.

Never write a tool that talks to this keyboard from several threads or processes without `src/gate.hpp`.

## Build

MSYS2 UCRT64 (`C:\msys64`): `./build.sh test`. The icon is drawn by `res/make_icon.py`.
`tests/e2e_preview.ps1` checks the whole app without touching the keyboard (it covers the screen briefly).
`bin/probe.exe info` lists the lamps; `bin/probe.exe test` shows a known pattern.
