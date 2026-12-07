# XTouch v2

A touch screen controller for Bambu Lab printers, running on the cheap ESP32-2432S028R ("CYD") 2.8" board.

> This is an **unofficial fork** of [XTouch](https://github.com/xperiments-in/xtouch) by Pedro Casaubon, rewritten from scratch in December 2026. It is not made or endorsed by Bambu Lab or by the original author. Use it at your own risk.

<p>
<img src="readme-assets/home.png" width="320" alt="Home screen while printing">
<img src="readme-assets/ams.png" width="320" alt="AMS filament page">
</p>

## Install

**[Open the web installer](https://masgar.github.io/xtouch/)** with Chrome or Edge on a computer. No tools to install.

1. Plug the board into the computer with a USB data cable and press **Install XTouch**. Tick *Erase device* the first time; leave it unticked to update and keep your settings.
2. Touch the arrows in the corners to calibrate the screen.
3. Join the **XTouch-Setup** Wi-Fi network (if it is not listed, add it by name, security: none) and fill in the form. It opens by itself, or go to `http://192.168.4.1`.
4. Cloud mode only: go back to your home Wi-Fi, open the address shown on the screen and sign in with your Bambu e-mail and the code you receive. No password is asked.

## What you need

- An ESP32-2432S028R board and a USB data cable.
- 2.4 GHz Wi-Fi.
- Your printer's serial number. IP address and access code are needed in LAN mode, and to print from the SD card in either mode. They are all shown on the printer's screen.

| Tested | Not tested |
|---|---|
| Board with one USB port | Board with two USB ports (`cyd-2usb`) |
| P1S, firmware 01.07.00.00 | P1P, X1 |
| One 4-slot AMS | Several AMS units, AMS HT |

Newer printer firmware may restrict commands from third party devices. Check before updating the printer.

## Cloud or LAN

- **Cloud**: the printer stays linked to your Bambu account. Needs internet and a sign in, which expires; the board warns you a week before. Only the global Bambu region is supported.
- **LAN**: the board talks to the printer directly. A printer that is still linked to the cloud shows its state but **silently ignores** temperature, fan and motion commands: use LAN Only mode on the printer, or Cloud mode on the board.

You can switch from *Settings* at any time.

## Features

- **Home**: progress, job name, time left, layers, pause/resume, stop, chamber light and print speed.
- **Temperature**: nozzle and bed targets in 5° steps, chamber reading.
- **Fans**: part, auxiliary and chamber fan, in 10% steps or on/off.
- **Move**: X, Y, Z and homing, 1 or 10 mm steps. Disabled while printing.
- **Filament**: AMS slots with material, color, remaining amount and humidity, plus the external spool. Load and unload, following each step and answering the printer's prompts.
- **Files**: print what is on the printer's SD card, from the recent jobs or the root folder. Choose the plate, the AMS slot (the matching one is preselected), bed leveling and timelapse.
- **Settings**: brightness, rotate the screen by 180°, touch calibration, Cloud/LAN, sign in again, reset.

<p>
<img src="readme-assets/temperature.png" width="240" alt="Temperature page">
<img src="readme-assets/fans.png" width="240" alt="Fans page">
<img src="readme-assets/move.png" width="240" alt="Move page">
<img src="readme-assets/print.png" width="240" alt="Print options for a file">
</p>

A value you have just changed stays orange until the printer confirms it.

**Pause acts at once, without asking.** Stop asks for confirmation. Check that the bed is clear before moving the axes or starting a print.

## Limitations

- Plates with more than one filament cannot be started from the board.
- If you skip reading a file, plate, material and number of filaments are not checked.
- Starting a file from the external spool has never been tried.
- Opening *Files* restarts the board, and so does leaving it. Reading a large file takes a while (about a minute for 15 MB).
- Of the printer errors, only the filament prompts are shown.
- No over-the-air updates: update over USB.

## Troubleshooting

| Problem | What to check |
|---|---|
| White screen or wrong colors | Install again with the other USB port choice |
| "Wi-Fi failed - opening setup" | Password, 2.4 GHz network, signal |
| Stuck on "Connecting to printer" | Printer on, exact serial number; in LAN mode also IP and access code; in Cloud mode try *Sign in again* |
| Values shown but commands do nothing | LAN mode with a cloud-linked printer: switch to Cloud |
| "Cannot read the SD card" | Card in the printer, correct IP and access code |
| Inaccurate touch | *Settings* → *Recalibrate* |
| Screen upside down in your case | *Settings* → *Rotate* (kept after updates and reset) |

To start over use *Settings* → *Reset*, or erase the whole board with `pio run -e cyd -t erase` and install again.

## Your data

Wi-Fi password, printer access code and the Bambu sign in token are stored **unencrypted** in the board's flash. Reset the board before giving it away. They are sent only to your printer, your network and Bambu's servers.

## Build from source

With [PlatformIO](https://platformio.org/):

```bash
git clone https://github.com/masgar/xtouch.git
cd xtouch
pio run -e cyd -t upload        # one USB port
pio run -e cyd-2usb -t upload   # two USB ports
pio device monitor              # serial log, 115200 baud
```

| Path | Content |
|---|---|
| `src/main.cpp` | Start up |
| `src/display.cpp` | Panel, touch and LVGL setup (LovyanGFX) |
| `src/ui.cpp` | Screens (LVGL 9, written by hand) |
| `src/printer.cpp`, `src/ams.cpp` | MQTT client, commands, printer and AMS state |
| `src/cloud.cpp` | Bambu account sign in |
| `src/portal.cpp`, `src/config.cpp` | First setup and saved settings |
| `src/files.cpp`, `src/ftps.cpp`, `src/zipscan.cpp`, `src/sliceinfo.cpp` | SD card files |

Free RAM is very limited: anything new on screen has to be tried on the real board.

## License and credits

Based on [XTouch](https://github.com/xperiments-in/xtouch) by Pedro Casaubon. Licensed under GPL-3.0: see [`LICENSE.md`](LICENSE.md) and [`gpl-3.0.txt`](gpl-3.0.txt). Libraries used: [`LICENSE-3RD-PARTY.md`](LICENSE-3RD-PARTY.md). List of changes: [`changelog.txt`](changelog.txt).
