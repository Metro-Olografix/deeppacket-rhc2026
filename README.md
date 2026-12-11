# DEEP PACKET for the RomHack Camp 2026 badge

An original formation shooter for the [RomHack Camp 2026 badge](https://github.com/CyberSaiyanIT/rhc2026-badge),
in the spirit of the old arcade cabinets. You are the sentinel on a firewall: hostile traffic
comes down in formation, dives at you, and whatever gets past the line costs network integrity.

![Title, a wave and the C2 core](docs/screens.png)

It is a [Tactility](https://github.com/TactilityProject/Tactility) app, written in C, a port of
the desktop game of the same name (Go and Ebiten). Everything on screen and everything you hear
is made in code at start: sprites from small character grids, a 5×7 font, the music loop and the
effects. There are no asset files.

The screenshots come from the test bench on a computer (see [Testing](#testing-on-a-computer)),
which runs the same game code as the badge.

## Playing

Hold the badge **turned 90° clockwise**, so the cross sits under the screen. The game is
vertical, 240×320.

| Button | |
|---|---|
| Cross, left/right | move. The guns fire by themselves |
| Cross, up/down | volume (it is the badge's own volume) |
| Prev (rewind) | null route: clears every enemy shot and hurts everything on screen. On the title: start |
| B | nothing: it sits next to A, and a slip there used to end the game |
| Play | start, pause |
| A | quit (it is the badge's own "back" button) |
| Next (fast forward) | re-initialise the screen, see [Known problems](#known-problems) |

Leave the title alone for ten seconds and the game plays itself.

### The rules

- **Integrity.** An enemy that dives past the firewall line takes 5% (a bot 3%) and comes back
  from the top. At 0% the network is breached and the game is over, whatever ships you have
  left. Clearing a wave gives 10% back.
- **Chains.** Kills in quick succession multiply the score, up to ×8. A diving enemy is worth
  double.
- **Capsules.** `P` adds a barrel (up to three), `S` a shield that takes one hit, `B` a null
  route. Losing a ship puts you back to one barrel.
- **Every fifth wave** is a C2 core: shoot its four shield nodes off, then the core. Below half
  health it speeds up.

| Enemy | Points | What it does |
|---|---|---|
| Probe | 50 | swoops at you along a curve and shoots |
| Worm | 80 | weaves down |
| Trojan | 120 | armoured (two hits), fires in fans of three |
| Locker | 200 | three hits; stops, charges, and its beam jams your guns for four seconds |
| Bot | 40 | steers at you and rams |

The 22 LEDs follow the game: the colour of the network (cyan to red as integrity drops) with a
scanner going back and forth, a flash in the colour of each enemy shot down, white on a null route,
blinking red when a C2 core arrives.

The hi score is kept on the badge, in `/data/deeppacket.hi`.

## Installing

Get the zip from the [releases](../../releases) and take `it.olografix.deeppacket.app` out of it,
or build it.

**Over Wi-Fi.** On the badge, connect to Wi-Fi and turn on the development service
(the Development app, among the settings). Then, from a computer on the same network:

```bash
curl -X PUT -F "elf=@it.olografix.deeppacket.app" http://BADGE_IP:6666/app/install
```

```bash
curl -X POST "http://BADGE_IP:6666/app/run?id=it.olografix.deeppacket"
```

The first installs it (it then shows up in the app list of the badge), the second starts it.

**From the microSD card.** Copy the `.app` file to the card, open it with the Files app of the
badge and confirm the installation. This is what the firmware source says; it has not been tried
yet with this app.

The package was built for the firmware in `CyberSaiyanIT/rhc2026-badge` (Tactility 0.8.0-dev,
ESP-IDF 5.5.2). It only works on this badge: it reads the buttons and drives the screen and the
speaker of this board directly.

## Building

A Tactility app is linked against the SDK of the firmware it will run on, and the SDK published
by the Tactility project is newer than the badge firmware. So the SDK is exported from the badge
firmware itself. With Docker:

1. Build the firmware as its README says (`firmware/tactility`, image `espressif/idf:v5.5.2`).
2. Export the SDK from the same folder: `python Buildscripts/release-sdk-current.py`.
   The export script looks for the LVGL library in the wrong place: copy
   `build/esp-idf/lvgl/liblvgl.a` to `Libraries/lvgl/binary/liblvgl.a` inside the exported
   `TactilitySDK` folder.
3. Build and pack the app:

```bash
TACTILITY_SDK_PATH=/path/to/TactilitySDK tools/build.sh
```

The package is `build/it.olografix.deeppacket.app`: a plain USTAR archive with the manifest and
`elf/esp32s3.elf`.

Two things that cost time:

- `sdkconfig.defaults` must stay as it is. The app shares FreeRTOS structures with the firmware,
  and with other options (even just another optimisation level) the app crashes when it starts.
- The firmware gives apps only the functions it exports, a subset of the C library among them
  (no `strchr`, for one). A missing function shows up only when the app is loaded on the badge.

## How it works

| File | |
|---|---|
| `main/Source/game.c` | the rules and all the drawing, with nothing that depends on the badge |
| `main/Source/sound.c` | the synthesiser (effects and music, 22050 Hz mono) and a six-voice mixer |
| `main/Source/main.c` | the badge: screen, buttons, speaker, hi score |
| `host/` | the test bench for a computer |

- **Screen.** A full-screen LVGL canvas does not go past 19 frames a second on this badge, so
  the game writes to the panel itself with `display_draw_bitmap()`. The SPI link carries about 30
  full screens a second; each frame is compared with what is on the panel, in 16×8 tiles, and
  only the tiles that changed are sent. That gives 36 to 42 frames a second. The LVGL tree is
  hidden while the game runs, and if LVGL writes to the panel anyway the game sends the whole
  frame again.
- **Buttons.** The keypad driver of the firmware reports one button at a time. The game reads
  them all from the AW9523B expander over I2C.
- **Sound.** The speaker amplifier is off until its power rail is switched on, and the function
  for that is not exported to apps: the game sets the same two expander pins, and checks them
  while it plays because the firmware turns the 5 V boost off with the LEDs. The app's main
  thread mixes and writes to the Tactility audio stream; the game runs in an LVGL timer.
- **LEDs.** The strip belongs to the firmware's NeoPixel service, which offers nothing to apps.
  While the game runs it takes the LED pin (GPIO3) away from the firmware's RMT channel and
  bit-bangs the WS2812 protocol itself, timed on the CPU cycle counter with interrupts off for
  0.7 ms a frame; on exit the pin goes back as it was.
- **Files.** Nothing is written to flash from the LVGL timer the game runs in. While flash is
  written the cache is off, and a task whose stack is in external RAM crashes in the middle of
  the write: that is how version 0.2.0 could wreck the data partition when it saved a hi score.
  The game now hands the score to the app's main thread, whose stack is in internal RAM.
- **Quitting.** The A button closes the app in front, whatever the app does. The game never
  quits by itself.

Compared with the desktop game: no glows, bloom, tube-screen effect, nebulae or streams of hex
digits (on this screen every pixel that changes costs SPI time), sprites do not rotate, the guns
fire by themselves, and the field is 240×320 instead of 270×480, with vertical distances and
speeds at two thirds so the timing stays the same.

## Testing on a computer

`game.c` and `sound.c` run on a computer too. The bench plays the demo or a scripted player with
the memory checkers on, saves frames as PPM pictures and counts the tiles that change per frame,
which is what a frame costs on the badge:

```bash
cc -O1 -g -fsanitize=address,undefined -Imain/Source host/host.c main/Source/game.c -lm -o dp_host
```

```bash
mkdir -p shots && ./dp_host shots 1 1 1800 300
```

The arguments are the folder, the first wave, demo (1) or scripted player (0), how many frames,
and how often to save one. The sound bench renders a sequence to a WAV file:

```bash
cc -O1 -g -fsanitize=address,undefined -Imain/Source host/snd_test.c main/Source/sound.c -lm -o snd_test
```

```bash
./snd_test out.wav
```

## Known problems

- **Do not use 0.2.0.** It saved the hi score from the wrong thread and could crash the badge at
  game over, leaving the data partition unreadable (apps and settings gone until it is flashed
  again). Fixed in 0.3.1.

- During the first tests the panel went white a few times while the game kept running. It has
  not happened again since the game took over the whole screen, and the cause was never found.
  The Next button re-initialises the panel.
- The comments in the source are in Italian.

## Credits and license

Made by NeURo of [Metro Olografix](https://www.olografix.org/) for the badge that
[Cyber Saiyan](https://www.cybersaiyan.it/) designed for RomHack Camp 2026, whose firmware is
built on [Tactility](https://github.com/TactilityProject/Tactility).

[MIT](LICENSE).
