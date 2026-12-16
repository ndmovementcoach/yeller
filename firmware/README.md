# Yeller firmware

One sketch, two libraries, no extra hardware.

```
firmware/
├── arduino/yeller/
│   ├── yeller.ino   ← the sketch (all the logic)
│   └── yeller.h     ← includes, board config, shared types, portal page
└── platformio.ini   ← optional command-line build of the same files
```

## Arduino IDE

1. Install **esp32 by Espressif Systems** (3.x) from the Boards Manager.
2. Install **LovyanGFX** and **ArduinoJson 7** from the Library Manager.
3. Open `arduino/yeller/yeller.ino`, keep `yeller.h` beside it.
4. Board: **ESP32 Dev Module**. Partition scheme: **Huge APP (3MB No OTA/1MB SPIFFS)**.
5. Upload.

## PlatformIO

```bash
pio run -t upload
pio device monitor
```

## What it uses

| Part | Pin / detail |
|---|---|
| Display | ST7789 240×320 on SPI2, backlight GPIO 21 |
| Touch | XPT2046 on SPI3 |
| RGB LED | R 4, G 16, B 17 — active LOW |

The LED goes green, then amber in the last two minutes, then red when a block
is overdue. White means nothing is on the screen.

## Portal

`http://yeller.local` once it is on your Wi-Fi, or `http://192.168.4.1` while
it runs its own access point. The portal is HTTP-only and has no password; keep
it on a trusted network. It stores tasks in NVS and never sends the Home
Assistant token back to the browser.

The ready-to-flash image and its manifest live in `../docs/firmware/`.
