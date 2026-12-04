# Display For VESC (DFV) v2

A dashboard for electric scooters and other light EVs with **VESC®** motor controllers.
It is built on a **Waveshare ESP32-S3-Zero** with a **3.5" ILI9488 (320×480)** SPI screen and **LVGL 9**.

The display talks **directly over Bluetooth LE**: no extra wiring to the controllers, no WiFi.

- **VESC Express**: both motor controllers are read through CAN forwarding, and the speed / power limit is applied through it.
- **JBD / Xiaoxiang smart BMS**: cell voltages, state of charge, current and temperature.
- **DFV Config Android app**: all settings, Bluetooth device pairing and a brake-light test.

[![Support me on Ko-fi](https://img.shields.io/badge/Ko--fi-Support%20me-FF5E5B?logo=ko-fi&logoColor=white)](https://ko-fi.com/warloo93)

> Hungarian documentation (more detail on the internals): [docs/README.hu.md](docs/README.hu.md)
>
> 3D-printed housing: **[Printables](PRINTABLES_LINK)**
>
> The previous version (ESP32 + UART + TFT_eSPI, WiFi web config) is kept in the [`v1-legacy`](../../tree/v1-legacy) branch.

---

## Features

**Screens** (a short press cycles between them, and the choice is remembered)

| Page | Content |
|---|---|
| **Main** | Speed, battery voltage and charge bar, power (with a lightning bolt that grows with load), controller and hub motor temperatures for both motors, odometer and trip, and a **NO LIMIT** banner when the limit is off |
| **Ride stats** | Ride time (counted above 2 km/h), top speed, peak power, peak controller temperatures and peak hub temperatures, per motor |
| **Battery** | Pack voltage, current, average BMS temperature, state of charge and every cell voltage (up to 21 cells shown) |
| **Standby** | Shown automatically when the VESCs are off but the BMS answers, for example with the key on or while charging. It shows a battery icon coloured by charge level. While charging it shows a bolt animation, the charge current and the **time until full** |

**Riding**

- **Two limit profiles**: *LIMIT* and *NO LIMIT*, each with its own max speed (km/h) and max power (W, whole scooter, shared between the controllers). A **5 s long press** toggles them. After every power-up the limit is **ON**.
  - Sent to every VESC as a temporary (RAM only) motor configuration, so the VESC's own stored settings are never overwritten.
  - It can only make things stricter than what is set in VESC Tool. Braking, motor current and duty are untouched.
  - It is re-sent until every VESC acknowledges it, then repeated every 5 s, in case a controller reboots.
- **Brake light** on a PWM output: a steady base brightness, and it flashes while regen braking. The frequency can be set.
- **Odometer** stored in flash: saved every full km and whenever the scooter stands still.
- **Dual-motor support**: CAN IDs are found automatically (or set by hand) and remembered for a fast reconnect.
- **BMS priority**: while the BMS is connected, voltage, battery current, SoC and peak power come from it. Otherwise they come from the VESCs.

**Configuration: DFV Config Android app**

- **Triple-click** the button and the display shows `CONFIG MODE`. For 2 minutes it can be found over Bluetooth as **"DFV Display"**.
- The VESC and BMS links **stay up** while you configure.
- In the app you can:
  - pick the VESC Express and the BMS from a Bluetooth scan done by the display;
  - set the limits, wheel diameter, motor pole pairs and brake light;
  - set or reset the odometer;
  - test the brake light;
  - see the link status (found CAN devices, VESC 1 / VESC 2 IDs, BMS cell count).
- Outside config mode the display is invisible and refuses writes. While a phone is connected nobody else can join.

---

## Hardware

| Part | Notes |
|---|---|
| Waveshare **ESP32-S3-Zero** | 4 MB flash, 2 MB PSRAM (QSPI) |
| **3.5" ILI9488** SPI display, 320×480 | 4-wire SPI, MISO not needed |
| **VESC Express** | On the CAN bus of your VESCs, BLE on, **no PIN** |
| **JBD / Xiaoxiang** BMS with Bluetooth | Optional |
| Push button | To GND, with a 10 kΩ pull-up and 100 nF filter capacitor (see below) |
| Brake light | LED driven through a logic-level MOSFET from the PWM pin |
| 3D-printed housing | [Printables](PRINTABLES_LINK), with M2.5 and M3 heat-set inserts |

### Wiring

| Signal | ESP32-S3-Zero |
|---|---|
| Display SCLK | GPIO12 |
| Display MOSI (SDI) | GPIO11 |
| Display CS | GPIO10 |
| Display DC (RS) | GPIO9 |
| Display RST | GPIO8 |
| Display backlight (LED/BL) | GPIO7 |
| Button (to GND) | **GPIO4** |
| Brake light (PWM → MOSFET gate) | GPIO5 |
| Spare buttons (reserved) | GPIO16, GPIO17 |
| Power | 3V3 / 5V / GND |

The display uses the S3's native SPI (IO-MUX) pins: only these run above 40 MHz. Do not use GPIO21, because the RGB LED of the board is on it.

**Button:**

```
3V3 ──[10k]──┬── GPIO4
             │
          [100nF]   [button]
             │         │
GND ─────────┴─────────┘
```

Put the capacitor close to the ESP pin. Do **not** use a pull-down: the firmware expects LOW = pressed.

Pins and SPI speed are set in [`lcd_config.h`](firmware/dfv-display/lcd_config.h).

---

## Firmware: build and flash (Arduino IDE)

1. Board package: **esp32 by Espressif, 3.x** (tested with 3.3.12).
2. Libraries (Library Manager):
   - **lvgl 9.5.x**
   - **LovyanGFX 1.2+**
   - **NimBLE-Arduino 2.x** (2.5.2 recommended, 2.3.0 also works)
3. Copy [`firmware/dfv-display/lv_conf.h`](firmware/dfv-display/lv_conf.h) to `Documents/Arduino/libraries/lv_conf.h`, **next to** the `lvgl` folder, not into it.
4. Tools menu:
   ```
   Board:            ESP32S3 Dev Module
   Flash Size:       4MB (32Mb)
   PSRAM:            QSPI PSRAM            <- required, LVGL lives there
   Partition Scheme: Huge APP (3MB No OTA/1MB SPIFFS)
   USB CDC On Boot:  Enabled               <- otherwise no serial monitor
   ```
5. Open `firmware/dfv-display/dfv-display.ino` and upload. If the upload does not start, hold **BOOT**, tap **RESET**, then release BOOT.

The image is ~1.0 MB of the 3 MB app partition.

---

## Android app

- **Install:** download [`android/release/DFV-Config.apk`](android/release/DFV-Config.apk) and install it. Allow installing from unknown sources. It needs Android 8.0 or newer.
- **Source:** [`android/`](android). Plain Kotlin, Android framework only, no external libraries. To build it:
  ```
  cd android
  ./gradlew assembleRelease        # needs the Android SDK (platform 35)
  ```

### First setup

1. **Triple-click** the button, and the display shows `CONFIG MODE`.
2. Open **DFV Config**, tap **Find display**, then tap **DFV Display**. On Android 11 and older, Location must be on for Bluetooth scanning.
3. **VESC Express:** tap *Scan Bluetooth* and pick the `[VESC]` entry (or type the address).
4. **BMS:** tap *Scan Bluetooth* and pick the `[JBD]` entry. **Close the Xiaoxiang app**, because the BMS allows only one Bluetooth connection.
5. Check the **Limit** and **Scooter** sections, then tap **Save**. The changes apply immediately.
6. Tap **Disconnect**, or triple-click again. Without a phone, config mode ends by itself after 2 minutes.

> The VESC Express also allows only one Bluetooth client. While the display is connected, use VESC Tool over **WiFi** (enable WiFi on the Express), or clear the Express address in the app.

---

## Button summary

| Action | Result |
|---|---|
| Short press | Next page (in standby: battery screen ↔ cell page) |
| Triple click | Config mode on / off |
| Long press (5 s) | Limit ON ↔ NO LIMIT |

---

## Bluetooth protocol (app ↔ display)

Custom GATT service `d1f0a000-5b3e-4c8a-9e21-7a4f00d5f0e1`:

| Characteristic | UUID ends | Access | Content |
|---|---|---|---|
| CONFIG | `…a001…` | read | JSON with every setting + `limit_on` |
| STATUS | `…a002…` | read | `{"vesc":{…},"bms":{…},"scan":0/1}`, refreshed every second |
| SET | `…a003…` | write / notify | `wheel=280&pole=15&…` (url-encoded form) → reply `Saved!` or the error |
| CMD | `…a004…` | write / notify | `scan`, `brake_test`, `reset_odo` → one JSON per found device, then `{"scan_end":N}`; otherwise `{"ok":…}` / `{"err":…}` |

The client must request a large MTU (the app asks for 247), because notifications are cut to MTU − 3 bytes.

---

## Project layout

```
firmware/dfv-display/   Arduino sketch
  dfv-display.ino       odometer, limits, brake light, button, app commands, UI feed
  ble_config.*          GATT server for the app (advertises only in config mode)
  vesc_link.*           VESC Express over BLE: CAN discovery, telemetry, limit profile
  bms_jbd.*             JBD BMS over BLE
  ui*.cpp, assets.h     LVGL pages
  lcd_config.h          display pins, SPI speed, rotation (LovyanGFX)
  lv_conf.h             LVGL configuration
  src/fonts/            generated fonts (tools/genfonts.sh)
android/                DFV Config app (Kotlin)
docs/README.hu.md       Hungarian documentation
```

---

## Support

If this project is useful to you, you can buy me a coffee on **[Ko-fi](https://ko-fi.com/warloo93)**. Thank you!

## Credits

- The original v1 was based on [Gh0513d/SVD](https://github.com/Gh0513d/SVD).
- VESC® is a registered trademark of Benjamin Vedder. This project is not affiliated with the VESC project.

## Disclaimer

This is a hobby project. A speed limit that depends on a Bluetooth link is not a certified safety feature. Test on a stand before riding, and follow your local rules for e-scooters.
