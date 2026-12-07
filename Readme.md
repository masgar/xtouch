# XTouch v2

Touch controller for Bambu Lab P1P/P1S/X1 printers on the ESP32-2432S028R ("CYD") 2.8" board. Rewritten from scratch.

## Features
- Home: progress ring, job name, time left, layers, pause/resume/stop (with confirmation), chamber light
- Heat: nozzle and bed targets (+/- 5, Off), chamber reading
- Fans: part/aux/chamber, 10% steps and on/off; print speed (4 levels) is on Home
- Move: X/Y/Z jog, home, 1/10 mm steps (disabled while printing)
- Files: print a `.3mf` from the SD card (recent jobs or root folder); the board restarts to read the card, then reads the chosen file to offer its plates and propose the matching AMS slot (single-filament plates only; large files take about a minute)
- Settings: brightness, touch recalibration, reset

## Setup
1. Enable **LAN Mode** on the printer and note IP, serial number and access code.
2. Flash: `pio run -e cyd -t upload` (use `-e cyd-2usb` for the two-USB-port variant).
3. On first boot the touch calibration runs, then the screen shows the `XTouch-Setup` Wi-Fi network. Connect and fill in the form.
4. To erase the settings: Settings tab, or hold BOOT while powering up.

## Layout
- `src/printer.cpp`: MQTT client in its own task, command queue, state parsing
- `src/display.cpp`: panel, touch and LVGL glue (LovyanGFX)
- `src/ui.cpp`: all screens (LVGL 9, no generated code)
- `src/portal.cpp`: first-run Wi-Fi/printer setup portal

Not in v1: AMS, HMS errors, external temperature sensor, OTA.

Licensed under GPL-3.0, see `LICENSE.md`.
