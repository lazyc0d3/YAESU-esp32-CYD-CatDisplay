# FT818 CAT display (ESP32-2432S028 "CYD")

Display-only CAT monitor for a Yaesu transceiver on the 2.8" 320x240 CYD. Based on F6CZV's
*FT857-Web-browser-CAT-ESP32*; touch and the web server have been removed.

> **Status:** not compiled or run on hardware by the author of this port. The sketch passes a syntax
> check against stub headers. Start with `DEMO_MODE 1`.

## Files

| File | Purpose |
|---|---|
| `FT857-CYD.ino` | Sketch: UI and CAT polling |
| `FT857D-ESP32.h/.cpp` | F6CZV's library, patched (configurable UART pins, short timeouts, `lastMode()`) |
| `User_Setup.h` | TFT_eSPI configuration for the CYD; copy over the library's `User_Setup.h` |

## Build setup

- Board: *ESP32 Dev Module*, ESP32 Arduino core **2.0.17**, library **TFT_eSPI 2.5.x**.
- Replace `libraries/TFT_eSPI/User_Setup.h` with the supplied file.
- The sketch folder must contain only the files above. Do not copy library files into it.
- Settings at the top of the sketch: `DEMO_MODE`, `SCREEN_ROTATION`, `INVERT_COLORS`, `CAT_BAUD`, CAT pins.
- Set `CAT_BAUD` to the radio's *CAT RATE* menu value.

## Wiring

```
Radio CAT jack                                  CYD
  GND  ------------------------------------- GND
  Radio TXD --[1k]--+------------------------ GPIO22  (UART RX, connector CN1)
                    +--[2.2k]-- GND           (3.4 V; 2k + 3.3k gives 3.1 V, safer)
  Radio RXD <-------------------------------- GPIO27  (UART TX, connector CN1)
  +13.8V --[fuse]--[buck converter to 5.0 V]-- P1 VIN
```

**Check the pin numbers of the radio's CAT/ACC jack in its manual before connecting anything.**
Use a buck converter to 5 V (not a 7805), add a fuse, a reverse-polarity diode and a TVS diode, and
keep radio and CYD grounds common. The CYD's own USB port must not be connected at the same time
as the radio supply unless a Schottky diode isolates the two 5 V sources.

## Display

- Header: title, VFO A/B, SPLIT, RX / ON AIR / NO LINK.
- Frequency: seven-segment digits with a scrolling tuning ruler (1 px = 100 Hz).
- Mode chip, DNR / DNF / DBF, and KYR / BK in CW modes.
- Segmented S-meter with peak hold; chase animation while transmitting; the RGB LED lights red on TX.
- Colours inverted: flip `INVERT_COLORS`. Red/blue swapped: enable `TFT_RGB_ORDER TFT_BGR` in `User_Setup.h`.
