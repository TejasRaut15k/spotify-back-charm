# Spotify Back Charm — ESP32 Bag Charm

A compact physical **Now Playing** display powered by an **ESP32** and a **2.4" 240×320 SPI TFT** screen (`320×240` Landscape). Designed in the style of the iOS Lock Screen music player, it displays the song title (with smooth marquee scrolling), artist name, rounded album artwork, playback controls, a live progress bar, and Wi-Fi status.

<p align="center">
  <img src="docs/images/display_photo.jpg" alt="Spotify Back Charm on 2.4-inch 240x320 SPI TFT" width="520" />
</p>

---

## Bill of Materials

| Component | Specification | Notes |
|---|---|---|
| Microcontroller | ESP32 Dev Module (`ESP32-WROOM-32`) | Standard 30-pin or 38-pin board |
| Display | 2.4" SPI TFT (`240×320`, `ST7789`, non-touch) | 8-pin SPI interface, configured in `320×240` landscape |
| Connecting Wires | Female-to-Female Dupont jumpers | 8 wires for display |
| Power Source | 5V Powerbank or 3.7V LiPo + TP4056 | Powers board via Micro-USB or `5V`/`GND` pins |
| Buttons | Built-in `BOOT` button (`GPIO 0`) | Optional external tactile buttons for Next / Prev |

---

## Wiring & Pinout

Connect the display directly to the ESP32 pins as defined in `platformio.ini`:

| Display Pin | ESP32 Pin | Function |
|---|---|---|
| `VCC` | `3.3V` | Power (`3.3V` regulated) |
| `GND` | `GND` | Ground |
| `CS` | `GPIO 5` | Chip Select |
| `RESET / RST` | `GPIO 4` | Hardware Reset |
| `A0 / DC` | `GPIO 2` | Data / Command select |
| `SDA / MOSI` | `GPIO 23` | SPI Data out |
| `SCK / SCLK` | `GPIO 18` | SPI Clock |
| `LED / BLK` | `3.3V` | Backlight power |

### Hardware Controls

Internal pull-ups are enabled in firmware. Connect optional tactile pushbuttons between the GPIO pin and `GND`:

| Pin | Function | Wiring |
|---|---|---|
| `GPIO 0` (`BOOT`) | Play / Pause | Built-in on ESP32 board (no wiring needed) |
| `GPIO 13` | Next Track | Pushbutton to `GND` (optional) |
| `GPIO 14` | Previous Track | Pushbutton to `GND` (optional) |

---

## Flash Firmware

Using VS Code with the PlatformIO extension:
1. Open the project folder in VS Code.
2. Connect the ESP32 using a data-capable USB cable.
3. Click the PlatformIO **Upload** button in the bottom status bar.

Alternatively, using the PlatformIO command-line tool:

```bash
pio run --target upload
```

---

## Hardware & Stability Design Notes

- **2.4" 240×320 Landscape & Color Calibration:** Built specifically for `240×320` SPI TFT (`ST7789`) panels rotated into a `320×240` landscape canvas (`tft.setRotation(1)`), with `-DTFT_RGB_ORDER=TFT_BGR` and `TJpgDec.setSwapBytes(true)` so album artwork and skin tones display with accurate color.
- **Direct JPEG Decoding:** Streams `300×300` cover artwork straight into memory and renders a crisp `156×156` rounded cover using `TJpg_Decoder` without writing to flash.
- **Current Spike and Flicker Mitigation:** Sets `WiFi.setTxPower(WIFI_POWER_8_5dBm)` and disables modem sleep (`WiFi.setSleep(false)`), keeping the shared `3.3V` rail stable for clean, flicker-free display output.
- **Reliable Playback & Auto-Recovery:** Non-blocking button controls refresh track state 400 ms after a press, Wi-Fi drops freeze timers until reconnected, and failed artwork downloads fall back to a vinyl placeholder and retry cleanly.

---

## Troubleshooting

| Issue | Cause | Solution |
|---|---|---|
| White screen / flickering | Insufficient power or voltage sag | Ensure TX power capping is present; verify display `VCC` is on `3.3V` and `GND` is secure |
| Wi-Fi dot stays gray | Cannot connect to hotspot | Ensure hotspot is enabled; on iPhone, toggle "Maximize Compatibility" |
| `"No device connected"` / `"Not Playing"` | No active Spotify session | Start playback on any device linked to your account (phone, web player, desktop) |
| Port not detected during flash | Missing USB-to-UART driver | Install CH340 or CP2102 driver for your operating system |
| Upload stuck on `Connecting` | ESP32 bootloader mode | Hold the `BOOT` button while PlatformIO displays `Connecting...`, then release |
