# Yeller

A cheap yellow screen that remembers your routines for you.

Yeller is a tiny ambient reminder for ADHD brains, built on the
**ESP32-2432S028R** ("Cheap Yellow Display"). Put it where you already look —
inside the car-key box, by the door, on the kitchen bench. It shows the next
daily reminder at the time it matters: take meds, pack lunch, go for a walk,
journal. Tap **Done** and it clears until tomorrow. No account, no subscription,
no cloud, no hub required.

This repository contains:

| Path | What it is |
|---|---|
| `docs/` | The GitHub Pages site: concept, interactive demo, flash button, build guide and printable reflector. |
| `docs/firmware/` | Ready-to-flash binaries and their ESP Web Tools manifests. |
| `firmware/arduino/yeller/` | The firmware as one Arduino sketch (`yeller.ino`, `yeller.h`, `qrcodegen.c`, `qrcodegen.h`). |
| `firmware/platformio.ini` | Builds that same sketch from the command line. |
| `docs/reflector.html` | Printable paper reflector template and assembly instructions. |

## What v0.2 does

- Daily reminders with an optional due time, e.g. 08:00 Take meds, 12:30 Go for
  a walk. Leave the time blank for an "any time" reminder.
- Shows one reminder at a time. Overdue reminders stay visible until handled;
  **Later** hides one until tomorrow; **Done** clears it for the rest of the day.
- The onboard RGB LED glows green while waiting, amber when the next routine is
  due within an hour, red once overdue, and soft white when everything is done.
- Top-bar **SETUP** chip opens a QR screen. In setup mode it shows a “Join Yeller Wi‑Fi” QR and a setup-page QR/address; once on home Wi‑Fi it shows the device’s local address.
- Night mode: schedule (start/end times) or front light-sensor (LDR) with schedule fallback; can dim/turn off screen and set LED brightness. Touch or optional PIR (IO22) wakes the screen for a configurable duration.
- Phone page at `http://yeller.local` (or the IP shown on screen) to add
  reminders, mark them done or later, set time/24-hour clock, scan/select Wi‑Fi, and adjust display/LED/night settings.
- Time zone setting supports Australia/Sydney (with daylight saving), UTC, or a
  manual UTC offset. The clock syncs over NTP once Wi-Fi is connected.
- Setup page links to a live **debug page** at `/debug` (LDR raw/smoothed/threshold,
  PIR input on IO22, night/wake state, Wi-Fi). The same values are printed to
  Serial at 115200 baud every 2 seconds for troubleshooting.

No PIR, no buzzer, no extra parts. v1 is just the screen, touch and glow.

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

This needs **no soldering and no extra parts** — just a CYD and a USB cable.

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

Saved Wi-Fi details live in the ESP32's NVS area. Choosing **Erase** in the
installer clears it. A normal (non-erase) browser install keeps NVS/Wi-Fi
details because the manifest flashes only the bootloader, partition table,
boot selector, and app (it does not write the NVS region). In Arduino IDE,
"Erase Flash: All Flash Contents" clears them too, while the default sketch
upload keeps them.

### Option 2 — Arduino IDE

1. Install [Arduino IDE 2.x](https://www.arduino.cc/en/software).
2. **File → Preferences → Additional boards manager URLs**, add
   `https://espressif.github.io/arduino-esp32/package_esp32_index.json`.
3. **Tools → Board → Boards Manager**, install **esp32 by Espressif Systems**
   (3.x).
4. **Sketch → Include Library → Manage Libraries**, install:
   - **LovyanGFX**
   - **ArduinoJson** (7.x)
5. Open `firmware/arduino/yeller/yeller.ino`. Keep `yeller.h`, `qrcodegen.h`
   and `qrcodegen.c` in the same folder; the IDE compiles them together.
   The default build is for the **dual-USB (ST7789)** board. For a **single
   Micro-USB (ILI9341)** board, add this line near the top of `yeller.h`,
   before the `class LGFX` block:

   ```cpp
   #define YELLER_PANEL_ILI9341
   ```
6. **Tools → Board → ESP32 Arduino → ESP32 Dev Module**.
   **Tools → Partition Scheme → Huge APP (3MB No OTA/1MB SPIFFS)**.
7. Select the port and press **Upload**.

The QR code generator is [Nayuki's QR Code generator](https://www.nayuki.io/page/qr-code-generator-library)
(MIT licensed); `qrcodegen.c` and `qrcodegen.h` are included in the sketch
folder so no extra library is needed.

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
the board restarts onto it, at `http://yeller.local`. Set your time zone on the
same page so the clock and reminder times are right.

Tap **SETUP** on the device screen to show the address and a QR code. Scan it
with your phone to open the phone page, add your reminders, and tap **Done** on
screen when you finish one.

No Wi-Fi is fine too: the device keeps running its own portal at
`http://192.168.4.1` whenever it cannot join a network, though the clock needs
Wi-Fi to sync.

## Rebuild the download binaries

After changing the sketch, rebuild both images that the browser installer serves:

```bash
cd firmware
pio run -e cyd
pio run -e cyd_micro_usb

ESPTOOL=~/.platformio/packages/tool-esptool/esptool
BOOT_APP0=~/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin

# optional merged full images (manual esptool flashing)
$ESPTOOL --chip esp32 merge-bin \
  -o ../docs/firmware/yeller-0.2.4.bin \
  --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x1000 .pio/build/cyd/bootloader.bin \
  0x8000 .pio/build/cyd/partitions.bin \
  0xe000 "$BOOT_APP0" \
  0x10000 .pio/build/cyd/firmware.bin

$ESPTOOL --chip esp32 merge-bin \
  -o ../docs/firmware/yeller-0.2.4-ili9341.bin \
  --flash-mode dio --flash-freq 40m --flash-size 4MB \
  0x1000 .pio/build/cyd_micro_usb/bootloader.bin \
  0x8000 .pio/build/cyd_micro_usb/partitions.bin \
  0xe000 "$BOOT_APP0" \
  0x10000 .pio/build/cyd_micro_usb/firmware.bin

# web-installer parts (preserve NVS/Wi-Fi on non-erase installs)
cp .pio/build/cyd/bootloader.bin ../docs/firmware/bootloader.bin
cp .pio/build/cyd/partitions.bin ../docs/firmware/partitions.bin
cp "$BOOT_APP0" ../docs/firmware/boot_app0.bin
cp .pio/build/cyd/firmware.bin ../docs/firmware/yeller-0.2.4-app.bin
cp .pio/build/cyd_micro_usb/firmware.bin ../docs/firmware/yeller-0.2.4-ili9341-app.bin
```

The manifests in `docs/firmware/` point at the split app parts (not the merged
image) so a normal browser install does not overwrite NVS/Wi-Fi. Bump
`YELLER_VERSION` in the matching `platformio.ini` environment, the app binary
filenames, and the manifests together when a version changes.

## Roadmap (not in v1)

- PIR motion sensor — wake the screen when you reach for your keys.
- Buzzer — optional audible nudge, with a mute.
- 3D-printed car-key box lid / wall mount.
- Battery + deep sleep.
- Weekday-only routines.

## License

MIT. See `LICENSE`. `qrcodegen.c` / `qrcodegen.h` are MIT licensed by Project
Nayuki.
