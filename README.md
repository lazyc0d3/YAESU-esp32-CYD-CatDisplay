<img width="960" height="1280" alt="cat display" src="https://github.com/user-attachments/assets/bdf8938a-c517-445d-bd42-fb6177f420ca" />


# FT818 CAT display (ESP32-2432S028 "CYD") - FT-991A style theme

Display-only CAT monitor for a Yaesu FT-817/818 family transceiver on the 2.8" 320x240 CYD, styled after
the FT-991A screen. Based on F6CZV's *FT857-Web-browser-CAT-ESP32*; touch, the web server and the supply-voltage
display were removed.

> **Status:** not compiled or run on hardware by the author of this port. The sketch passes a syntax check,
> and its drawing code was run in a pixel-level emulator with the real fonts to check the layout.
> Start with `DEMO_MODE 1`.

## Files

| File | Purpose |
|---|---|
| `FT857-CYD.ino` | Sketch: UI and CAT polling |
| `FT857D-ESP32.h/.cpp` | F6CZV's library, patched (UART pins, short timeouts, raw status bytes, EEPROM reads) |
| `User_Setup.h` | TFT_eSPI configuration for the CYD; copy over the library's `User_Setup.h` |

## Build setup

- Board: *ESP32 Dev Module*, ESP32 Arduino core **2.0.17**, library **TFT_eSPI 2.5.x**.
- Replace `libraries/TFT_eSPI/User_Setup.h` with the supplied file.
- The sketch folder must contain only the files above. Do not copy library files into it.
- Settings at the top of the sketch: `DEMO_MODE`, `SCREEN_ROTATION`, `INVERT_COLORS`, `CAT_BAUD`, CAT pins.
  Keep the `INVERT_COLORS` and `CAT_BAUD` values that worked for you before.

## Screen

| Area | Content |
|---|---|
| Top bar | VFO-A/B and the title |
| Blue band | Large mode box, NO LINK / ON AIR / HI-SWR label, big rounded italic frequency. Band turns red while transmitting |
| Meter | S-meter (red above S9) and PO bar while transmitting. PO scale is approximate: meter steps 0-15 drawn as 0-5 W |
| Graph | Scrolling signal history (about 15 s); red while transmitting |
| Soft keys | AGC (AUTO/FAST/SLOW/OFF), NB, ATT, RF PWR (HIGH/L3/L2/L1) |

The S-meter is read about 14 times per second (TX status every other reading), with an almost immediate attack and a
release of about 0.7 s from full scale. The TX status is still checked about 7 times per second.

## Fonts

Numbers use the rounded FreeSans Bold Oblique fonts that ship with TFT_eSPI. Do not `#include` font files in the
sketch: TFT_eSPI loads them itself and a second include causes "redefinition" errors.

## ATT: why it lags, and the BOOT button

AGC, NB and TX power are read live from the radio. **ATT is not**: it is stored in the per-VFO record, and the radio
keeps the working copy of that record in RAM, writing it to memory only when you switch VFO or band. So after pressing
ATT on the radio, the display keeps the old value until the radio stores it.

Press the **BOOT button** on the CYD (small button on the back, GPIO0): the sketch switches the VFO A/B twice (the radio
stores its settings on the first switch and returns to the original VFO on the second), then re-reads. It does nothing
while transmitting or without a link. If you never press it, nothing changes. Each press causes a brief audible blip
on the radio. Open the Serial Monitor (115200) to see `record ... byte 2 = ...` lines when the stored value changes.

ATT does not work on 144/430 MHz (per the FT-817/818 manual), so it stays off there.

## Where the data comes from

- CAT commands: frequency and mode, RX status (S-meter), TX status (power, HI SWR).
- Radio memory reads (FT-817 memory map by KA7OEI): VFO A/B (0x55), AGC and NB (0x57), band per VFO (0x59), TX power
  (0x79) and the per-VFO record for ATT. The FT-818 is assumed to use the same map. If a value looks wrong, tell the
  author which one.

## Wiring

```
Radio CAT jack                                  CYD
  GND  ------------------------------------- GND
  Radio TXD --[1k]--+------------------------ GPIO22  (UART RX, connector CN1)
                    +--[2.2k]-- GND           (3.4 V; 2k + 3.3k gives 3.1 V, safer)
  Radio RXD <-------------------------------- GPIO27  (UART TX, connector CN1)
  +13.8V --[fuse]--[buck converter to 5.0 V]-- P1 VIN
```

- **Check the pin numbers of the radio's CAT/ACC jack in its manual before connecting anything.**
- Use a buck converter to 5 V (not a 7805), add a fuse, a reverse-polarity diode and a TVS diode, and keep radio and
  CYD grounds common. Do not connect the CYD's USB port at the same time as the radio supply unless a Schottky
  diode isolates the two 5 V sources.
- The resistor divider on GPIO35 that measured the supply voltage is no longer needed.
- Colours inverted: flip `INVERT_COLORS`. Red/blue swapped: enable `TFT_RGB_ORDER TFT_BGR` in `User_Setup.h`.

Based on work by Phil-f6czv https://github.com/Phil-f6czv/FT857-Web-browser-CAT-ESP32/tree/master 

MIT License

Copyright (c) 2020 Phil-f6czv

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
