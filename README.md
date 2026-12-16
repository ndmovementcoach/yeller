# Yeller

A cheap yellow screen that remembers for you.

Yeller is a tiny desk display for ADHD brains, built on the
**ESP32-2432S028R** ("Cheap Yellow Display"). It shows one thing at a time,
makes time visible, and gives you a satisfying "done". It can sync with Home
Assistant or run entirely on its own, with no account, no subscription and no
cloud.

This repository contains:

| Path | What it is |
|---|---|
| `docs/` | The GitHub Pages site: concept, demo, flash button, build guide and printable reflector. |
| `docs/firmware/` | The ready-to-flash binary and its ESP Web Tools manifest. |
| `firmware/arduino/yeller/` | The firmware as one Arduino sketch (`yeller.ino` + `yeller.h`). |
| `firmware/platformio.ini` | Builds that same sketch from the command line. |
| `docs/reflector.html` | Printable paper reflector template and assembly instructions. |

## Publish the page (GitHub Pages)

1. Create a new repository on GitHub, e.g. `yeller`.
2. Push this folder to it:
   ```bash
   git init
   git add .
   git commit -m "Yeller concept and firmware"
   git branch -M main
   git remote add origin https://github.com/ndmovementcoach/yeller.git
   git push -u origin main
   ```
3. In the repository, open **Settings → Pages**.
4. Under **Build and deployment → Source**, choose **Deploy from a branch**.
5. Set the branch to **main** and the folder to **/docs**, then **Save**.
6. The site appears at `https://ndmovementcoach.github.io/yeller/` within a minute.

The browser flasher only works over **https**, which GitHub Pages provides. It
also needs Chrome or Edge on a desktop; Firefox and Safari cannot talk to a
serial port.

## Flash the firmware

The first version needs **no soldering and no extra parts** — just a CYD and a
USB cable. The onboard RGB LED is the ambient reminder, and the touchscreen is
the only input.

### Option 1 — from the browser (nothing to install)

1. Open the published site on a laptop in Chrome or Edge.
2. Plug the CYD in with a **data-capable** USB cable.
3. Choose the build for your board and pick the serial port:

   | Board | Ports | Display | Build |
   | --- | --- | --- | --- |
   | Single Micro-USB CYD | one Micro-USB | ILI9341 | **Install Micro-USB** |
   | Dual-USB CYD | USB-C + Micro-USB | ST7789 | **Install USB-C** |

The two builds differ only in the display/touch driver, so flashing the wrong
one gives a white screen. Everything else is identical.

This uses [ESP Web Tools](https://esphome.github.io/esp-web-tools/) and the
prebuilt images in `docs/firmware/`. If no port appears, hold **BOOT** while
plugging the cable in. Some boards use a CH340 or CP210x USB chip; install that
driver if the port still does not show up.

### Option 2 — Arduino IDE

1. Install [Arduino IDE 2.x](https://www.arduino.cc/en/software).
2. **File → Preferences → Additional boards manager URLs**, add
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`.
3. **Tools → Board → Boards Manager**, install **esp32 by Espressif Systems**
   (3.x).
4. **Sketch → Include Library → Manage Libraries**, install:
   - **LovyanGFX**
   - **ArduinoJson** (7.x)
5. Open `firmware/arduino/yeller/yeller.ino` and keep `yeller.h` beside it.
   The default build is for the **dual-USB (ST7789)** board. For a **single
   Micro-USB (ILI9341)** board, add this line near the top of `yeller.h`,
   before the `class LGFX` block:

   ```cpp
   #define YELLER_PANEL_ILI9341
   ```
6. **Tools → Board → ESP32 Arduino → ESP32 Dev Module**.
   **Tools → Partition Scheme → Huge APP (3MB No OTA/1MB SPIFFS)**.
7. Select the port and press **Upload**.

If the upload hangs on `Connecting...`, hold **BOOT**, tap **EN**, release
both, and upload again. The serial monitor runs at 115200 baud.

### Option 3 — PlatformIO

```bash
cd firmware
pio run -e cyd -t upload            # dual USB / ST7789
pio run -e cyd_micro_usb -t upload  # single Micro-USB / ILI9341
```

The sketch lives in `firmware/arduino/yeller/`; `platformio.ini` points at it,
so there is only one copy of the code. The panel is selected with a build flag
(`YELLER_PANEL_ILI9341` in `cyd_micro_usb`).

### First boot

The device creates a Wi-Fi network called **Yeller**. Join it from your phone
and open `http://192.168.4.1`. Enter your own 2.4GHz network on that page and
the board restarts onto it, at `http://yeller.local`. Add a few tasks and it
starts showing the first one.

No Wi-Fi is fine too: the device keeps running its own portal at
`http://192.168.4.1` whenever it cannot join a network.

### Optional: Home Assistant

Yeller works on its own, but if you run Home Assistant you can point it at a
`todo.` list:

- Create a long-lived access token in your HA profile.
- In the Yeller portal, choose **Home Assistant** under *Where tasks live*.
- Enter the URL (e.g. `http://homeassistant.local:8123`), the token, and the
  entity (e.g. `todo.yeller`).
- Press **Save**, then **Sync now**.

Yeller reads `todo.get_items` and marks items complete with
`todo.update_item`. If HA is unreachable it keeps the last list and keeps
working.

Do not expose the Yeller portal to the internet. The token stays on the device
and is never sent to the browser.

## Rebuild the download binaries

After changing the sketch, rebuild both images that the browser installer serves:

```bash
cd firmware
pio run -e cyd
pio run -e cyd_micro_usb

ESPTOOL=~/.platformio/packages/tool-esptool/esptool
BOOT_APP0=~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin

# dual USB / ST7789 (original filename, for existing links)
$ESPTOOL --chip esp32 merge-bin \
  -o ../docs/firmware/yeller-0.1.0.bin \
  --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x1000 .pio/build/cyd/bootloader.bin \
  0x8000 .pio/build/cyd/partitions.bin \
  0xe000 "$BOOT_APP0" \
  0x10000 .pio/build/cyd/firmware.bin

# single Micro-USB / ILI9341
$ESPTOOL --chip esp32 merge-bin \
  -o ../docs/firmware/yeller-0.1.1-ili9341.bin \
  --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x1000 .pio/build/cyd_micro_usb/bootloader.bin \
  0x8000 .pio/build/cyd_micro_usb/partitions.bin \
  0xe000 "$BOOT_APP0" \
  0x10000 .pio/build/cyd_micro_usb/firmware.bin
```

Each manifest in `docs/firmware/` points at one merged image. Bump
`YELLER_VERSION` in the matching `platformio.ini` environment, the binary
filename and its manifest together when a version changes.

## Roadmap

Version 1 deliberately stays small. Ideas parked for later:

- PIR motion sensor — wake the screen when you sit down.
- Buzzer — optional audible nudge, with a mute.
- 3D-printed stand / wall mount.
- Battery + deep sleep.
- Multiple todo lists and per-task focus lengths.

## License

MIT. See `LICENSE`.
