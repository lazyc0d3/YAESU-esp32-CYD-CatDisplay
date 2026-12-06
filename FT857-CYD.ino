/*
  FT818 CAT display for the ESP32-2432S028 ("CYD")

  Based on "FT857-Web-browser-CAT-ESP32" by Ph. Lonc, F6CZV (TTGO T-Display).
  FT-857 CAT library derived from the work of James Buck, VE3BUX.
  This code is provided "as is", without any warranty. Use at your own risk.

  Display only: no touch, no Wi-Fi, no web server.
  - 320x240 landscape "cyber" UI: seven-segment frequency with ghost digits and a scrolling
    tuning ruler, segmented ramp S-meter with peak hold, neon chips for VFO / SPLIT / mode / AGC / NB / TX power.
  - Frequency and S-meter panels are drawn off-screen (TFT_eSprite): no flicker.
  - "NO LINK" state when the radio does not answer; the UI keeps running.
  - DEMO_MODE simulates a radio so the UI can be tested on the bench.
  - The onboard RGB LED lights red while transmitting.

  WIRING (CYD connector CN1, see README.md)
    Radio CAT TXD ---[1k]---+---> CYD GPIO22 (UART2 RX)   5 V -> 3.3 V divider
                            +---[2.2k]--- GND
    Radio CAT RXD <------------- CYD GPIO27 (UART2 TX)
    Radio GND  --------------- CYD GND
  CHECK the pin numbers of your radio's CAT jack in its manual before wiring.

  LIBRARIES: ESP32 Arduino core 2.0.17, TFT_eSPI 2.5.x (with the supplied User_Setup.h).
*/

// ------------------------------- USER SETTINGS -------------------------------
#define DEMO_MODE        0      // 1 = simulated radio (no CAT needed), for UI testing
#define USE_RGB_LED      1      // onboard RGB LED lights red while transmitting
#define SCREEN_ROTATION  1      // 1 = landscape, 3 = landscape rotated 180 degrees
#define INVERT_COLORS    1      // 1 = force panel inversion ON, 0 = force OFF (colours wrong? flip it)

#define CAT_BAUD         38400  // must match the radio's menu "CAT RATE" (4800/9600/38400)
#define CAT_RX_PIN       22     // CYD CN1  <- radio TXD (through the divider!)
#define CAT_TX_PIN       27     // CYD CN1  -> radio RXD
// -----------------------------------------------------------------------------

#include <SPI.h>
#include <TFT_eSPI.h>
#include <HardwareSerial.h>
#include "FT857D-ESP32.h"
// Orbitron_Light_24 / _32 are loaded by TFT_eSPI itself (User_Setups/User_Custom_Fonts.h, active
// because LOAD_GFXFF is defined). Do NOT #include them here: that gives "redefinition" errors.
#ifndef GFXFF
#define GFXFF 1          // font selector meaning "use the free font set with setFreeFont()"
#endif

// ------------------------------ board constants ------------------------------
#define LED_R        4          // RGB LED, active LOW
#define LED_G        16
#define LED_B        17

// -------------------------------- colour palette -----------------------------
#define C565(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|(((b)&0xFF)>>3)))
#define C_BG      C565(2,5,14)
#define C_SCAN    C565(5,11,24)
#define C_GRID    C565(18,36,64)
#define C_UNLIT   C565(10,22,40)
#define C_CYAN    C565(0,229,255)
#define C_CYAN_D  C565(0,92,112)
#define C_CYAN_G  C565(0,48,64)
#define C_MAG     C565(255,36,190)
#define C_MAG_D   C565(120,12,88)
#define C_MAG_G   C565(70,6,52)
#define C_AMB     C565(255,176,0)
#define C_GRN     C565(40,255,150)
#define C_RED     C565(255,48,72)
#define C_DIM     C565(96,126,158)
#define C_WHITE   C565(225,242,255)

// ---------------------------------- layout -----------------------------------
#define Y_HDR     0             // header            28 px
#define Y_FREQ    30            // frequency panel   74 px
#define Y_MODE    108           // mode / DSP row    38 px
#define Y_METER   150           // S-meter panel     84 px
#define METER_H   84

// -------------------------------- globals ------------------------------------
TFT_eSPI    tft  = TFT_eSPI();
TFT_eSprite sprF = TFT_eSprite(&tft);   // frequency panel   320 x 74
TFT_eSprite sprM = TFT_eSprite(&tft);   // S-meter panel     320 x METER_H

FT857D radio;

// radio state
bool   On_Air = false;
bool   Split = false;
String VFO1 = "a";
uint8_t agcMode = 0;                      // 0 AUTO, 1 FAST, 2 SLOW, 3 OFF   (EEPROM 0x57 bits 1-0)
bool   nbOn = false;                      // noise blanker                    (EEPROM 0x57 bit 5)
uint8_t txPwr = 0;                        // 0 HIGH, 1 L3, 2 L2, 3 L1         (EEPROM 0x79 bits 1-0)
String radmode = "   ";
unsigned long frequency_int = 0;          // frequency in units of 10 Hz
bool   linkOK = false;

// S-meter animation
int    sLevel = 0;                        // 0..15 target (S0..S9, S9+10 .. S9+60)
float  sDisp  = 0;                        // smoothed value shown
int    sPeak  = 0;
uint32_t sPeakT = 0, sPeakStep = 0, sAnimT = 0;

// polling schedule
uint32_t tFast = 0, tMid = 0, tSlow = 0, tLink = 0;

// redraw signatures
uint32_t sigH = ~0u, sigM = ~0u, sigMeter = ~0u;
unsigned long lastF = ~0UL;
uint8_t  lastFs = 255;

// ------------------------------- small helpers -------------------------------
static uint16_t lerp565(uint16_t a, uint16_t b, uint8_t t) {      // t: 0..255
  int ar = (a >> 8) & 0xF8, ag = (a >> 3) & 0xFC, ab = (a << 3) & 0xF8;
  int br = (b >> 8) & 0xF8, bg = (b >> 3) & 0xFC, bb = (b << 3) & 0xF8;
  int r = ar + (((br - ar) * t) >> 8);
  int g = ag + (((bg - ag) * t) >> 8);
  int bl = ab + (((bb - ab) * t) >> 8);
  return C565(r, g, bl);
}

static void setLed(bool red) {
#if USE_RGB_LED
  digitalWrite(LED_R, red ? LOW : HIGH);
#endif
}

int levelFromString(const String &s) {
  if (s.length() < 2 || s[0] != 'S') return 0;
  if (s.startsWith("S9+")) return 9 + constrain((int)(s.substring(3).toInt() / 10), 1, 6);
  return constrain(s[1] - '0', 0, 9);
}

String levelToString(int l) {
  if (l <= 9) return "S" + String(l);
  return "S9+" + String((l - 9) * 10);
}

String modeName() { String m = radmode; m.trim(); return m; }

// ------------------- exact text placement for the Orbitron fonts -------------
// A glyph's advance width includes side bearings, and TFT_eSPI measures the vertical position from
// the tallest glyph of the font (33 px for Orbitron 32, but digits and capitals are only 24 px high).
// Centering with textWidth() therefore looks off. These helpers use the real "ink" box instead.
// (No custom struct in the signatures: the Arduino IDE's auto-generated prototypes would not see it.)
static void measureInk(const GFXfont *f, const char *s, int &left, int &right, int &ab) {
  const GFXglyph *gl = f->glyph;
  const int first = f->first, last = f->last;
  left = 0; right = 0; ab = 0;
  for (int c = first; c <= last; c++) { int a = -gl[c - first].yOffset; if (a > ab) ab = a; }
  int cur = 0; bool isFirst = true;
  for (; *s; s++) {
    int c = (uint8_t)*s;
    if (c < first || c > last) continue;
    const GFXglyph &gg = gl[c - first];
    if (isFirst) { left = cur + gg.xOffset; isFirst = false; }
    right = cur + gg.xOffset + gg.width;
    cur += gg.xAdvance;
  }
}

static int inkWidth(const GFXfont *f, const char *s) {
  int l, r, a;
  measureInk(f, s, l, r, a);
  return r - l;
}
static int capHeight(const GFXfont *f) { return -f->glyph['H' - f->first].yOffset; }

// ax = x of the ink's left edge (align 0) or of the ink's centre (align 1); baseline = y of the baseline.
static void glowTextAt(TFT_eSPI &g, const char *s, int ax, int baseline, int align,
                       uint16_t col, uint16_t glow, const GFXfont *f) {
  int mLeft, mRight, mAb;
  measureInk(f, s, mLeft, mRight, mAb);
  int x0 = (align == 1) ? ax - (mLeft + mRight) / 2 : ax - mLeft;
  g.setFreeFont(f);
#ifdef L_BASELINE
  g.setTextDatum(L_BASELINE);
  const int y0 = baseline;
#else
  g.setTextDatum(TL_DATUM);
  const int y0 = baseline - mAb;
#endif
  g.setTextColor(glow);
  g.drawString(s, x0 - 1, y0, GFXFF);
  g.drawString(s, x0 + 1, y0, GFXFF);
  g.drawString(s, x0, y0 - 1, GFXFF);
  g.drawString(s, x0, y0 + 1, GFXFF);
  g.setTextColor(col);
  g.drawString(s, x0, y0, GFXFF);
  g.setTextDatum(TL_DATUM);
}

// ------------------------------- radio polling -------------------------------
#if DEMO_MODE
void demoStep(uint32_t now) {
  static uint32_t t = 0;
  static long f = 1425000;                 // 14.250.00 MHz
  static int dir = 1;
  if (now - t < 100) return;
  t = now;
  linkOK = true;
  f += dir * 37;
  if (f > 1432000 || f < 1422000) dir = -dir;
  frequency_int = f;
  radmode = ((now / 6000) % 2) ? "LSB" : "USB";
  VFO1 = ((now / 9000) % 2) ? "b" : "a";
  Split = ((now / 13000) % 2);
  On_Air = ((now / 1000) % 30) >= 26;      // simulated TX every 30 s for 4 s
  if (!On_Air) sLevel = constrain(sLevel + (int)random(-2, 3), 0, 15);
  else sLevel = 0;
  agcMode = (now / 7000) % 4;
  nbOn = (now / 5000) % 2;
  txPwr = (now / 11000) % 4;
}
#else
void pollFast() {                          // TX state + S-meter
  On_Air = radio.chkTx();
  if (!On_Air) sLevel = levelFromString(radio.getSMeter());
  else sLevel = 0;
}

void pollMid() {                           // frequency + mode (single CAT query)
  unsigned long f = radio.getFreqMode();
  String m = radio.lastMode();
  bool ok = (m != "UNK") && f > 0 && f < 50000000UL;   // garbage / timeout -> no link
  linkOK = ok;
  if (ok) {
    frequency_int = f;
    radmode = m;
  }
}

void pollSlow() {                          // settings stored in the radio EEPROM
  VFO1  = radio.getVFO();
  Split = radio.getSPLIT_status();
  byte b57 = radio.readEEPROM(0x57);        // FT-817 memory map (KA7OEI): AGC mode, noise blanker
  agcMode = b57 & 0x03;
  nbOn    = b57 & 0x20;
  byte b79 = radio.readEEPROM(0x79);        // TX power setting (all bands)
  txPwr   = b79 & 0x03;
}
#endif

void pollRadio(uint32_t now) {
#if DEMO_MODE
  demoStep(now);
#else
  if (!linkOK) {                           // radio off / not connected: probe slowly
    if (now - tLink < 1500) return;
    tLink = now;
    pollMid();
    return;
  }
  if (now - tFast >= 100) { tFast = now; pollFast(); }
  if (now - tMid  >= 250) { tMid  = now; pollMid();  }
  if (now - tSlow >= 800) { tSlow = now; pollSlow(); }
#endif
}

// ------------------------------- drawing helpers -----------------------------
static void panelFrame(TFT_eSPI &g, int x, int y, int w, int h, int c, uint16_t col) {
  g.drawFastHLine(x + c, y, w - c, col);                       // top
  g.drawFastVLine(x + w - 1, y, h - c, col);                   // right
  g.drawLine(x + w - 1, y + h - 1 - c, x + w - 1 - c, y + h - 1, col);
  g.drawFastHLine(x, y + h - 1, w - c, col);                   // bottom
  g.drawFastVLine(x, y + c, h - c, col);                       // left
  g.drawLine(x, y + c, x + c, y, col);
}

static void scanlines(TFT_eSPI &g, int x, int y, int w, int h) {
  for (int yy = y; yy < y + h; yy += 3) g.drawFastHLine(x, yy, w, C_SCAN);
}

static void chip(TFT_eSPI &g, int x, int y, int w, int h, const char *txt, bool on,
                 uint16_t col, bool solid = false) {
  if (on && solid) {
    g.fillRoundRect(x, y, w, h, 4, col);
    g.setTextColor(C_BG);
  } else if (on) {
    g.fillRoundRect(x, y, w, h, 4, lerp565(C_BG, col, 46));
    g.drawRoundRect(x, y, w, h, 4, col);
    g.setTextColor(col);
  } else {
    g.fillRoundRect(x, y, w, h, 4, C_BG);
    g.drawRoundRect(x, y, w, h, 4, C_GRID);
    g.setTextColor(lerp565(C_BG, C_DIM, 150));
  }
  g.setTextDatum(MC_DATUM);
  g.drawString(txt, x + w / 2, y + h / 2 + 1, 2);
  g.setTextDatum(TL_DATUM);
}

// ---------------------------------- header -----------------------------------
void drawHeader() {
  tft.fillRect(0, Y_HDR, 320, 29, C_BG);
  const GFXfont *f = &Orbitron_Light_24;
  glowTextAt(tft, "FT818", 8, Y_HDR + 14 + capHeight(f) / 2, 0, C_CYAN, C_CYAN_G, f);   // ends at x ~ 94

  String v = linkOK ? String("VFO ") + (VFO1 == "a" ? "A" : "B") : String("VFO -");
  chip(tft, 106, Y_HDR + 4, 64, 21, v.c_str(), linkOK, C_CYAN);
  chip(tft, 176, Y_HDR + 4, 54, 21, "SPLIT", linkOK && Split, C_AMB);

  if (!linkOK)      chip(tft, 244, Y_HDR + 3, 68, 23, "NO LINK", true, C_AMB);
  else if (On_Air)  chip(tft, 244, Y_HDR + 3, 68, 23, "ON AIR", true, C_RED, true);
  else              chip(tft, 244, Y_HDR + 3, 68, 23, "RX", true, C_GRN);

  tft.drawFastHLine(0, Y_HDR + 28, 320, C_GRID);
  tft.drawFastHLine(0, Y_HDR + 28, 72, On_Air ? C_MAG : C_CYAN);
}

// ------------------------------- frequency panel -----------------------------
void drawFreq() {
  TFT_eSprite &g = sprF;
  const bool tx = On_Air;
  const uint16_t acc  = tx ? C_MAG   : C_CYAN;
  const uint16_t accD = tx ? C_MAG_D : C_CYAN_D;
  const uint16_t glow = tx ? C_MAG_G : C_CYAN_G;
  const uint16_t ghost = lerp565(C_BG, acc, 26);

  g.fillSprite(C_BG);
  scanlines(g, 2, 2, 316, 70);
  panelFrame(g, 0, 0, 320, 74, 10, accD);
  g.drawFastHLine(10, 0, 36, acc);                 // bright corner accents
  g.drawFastHLine(284, 73, 36, acc);

  const unsigned long f = frequency_int;
  const unsigned long mhz = f / 100000UL, khz = (f / 100UL) % 1000UL, t10 = f % 100UL;
  const int y0 = 8;
  const int mx[3] = {14, 48, 82};                  // MHz digit cells (32 px + 2 px gap)
  const int dotx = 116;
  const int kx[3] = {130, 164, 198};               // kHz digit cells

  // ghost "8" segments in every cell, like an unlit display
  g.setFreeFont(NULL);
  g.setTextDatum(TL_DATUM);
  g.setTextColor(ghost);
  for (int i = 0; i < 3; i++) { g.drawChar('8', mx[i], y0, 7); g.drawChar('8', kx[i], y0, 7); }

  auto lit = [&](char c, int x) {
    g.setTextColor(glow);
    g.drawChar(c, x - 1, y0, 7);
    g.drawChar(c, x + 1, y0, 7);
    g.setTextColor(acc);
    g.drawChar(c, x, y0, 7);
  };

  g.setTextColor(linkOK ? acc : accD);
  g.drawChar('.', dotx, y0, 7);

  if (linkOK) {
    if (mhz >= 100) lit('0' + (mhz / 100) % 10, mx[0]);
    if (mhz >= 10)  lit('0' + (mhz / 10) % 10,  mx[1]);
    lit('0' + mhz % 10, mx[2]);
    lit('0' + khz / 100, kx[0]);
    lit('0' + (khz / 10) % 10, kx[1]);
    lit('0' + khz % 10, kx[2]);

    char b[4]; snprintf(b, sizeof b, "%02lu", t10);   // 100 Hz / 10 Hz digits
    glowTextAt(g, b, 240, y0 + 48, 0, C_AMB, C565(70, 48, 0), &Orbitron_Light_32);  // baseline = bottom of the big digits
    g.setFreeFont(NULL);
    g.setTextColor(C_DIM);
    g.setTextDatum(TL_DATUM);
    g.drawString("MHz", 242, y0 + 2, 2);

    // tuning ruler: 1 px = 100 Hz, ticks every kHz, long tick every 10 kHz
    const long base = (long)(f / 100UL);
    for (int k = -18; k <= 18; k++) {
      long K = base + k;
      if (K < 0) continue;
      long xx = 160 + (K * 100 - (long)f) / 10;
      if (xx < 6 || xx > 313) continue;
      int hgt = (K % 10 == 0) ? 9 : ((K % 5 == 0) ? 6 : 3);
      g.drawFastVLine(xx, 72 - hgt, hgt, (K % 10 == 0) ? acc : accD);
    }
    g.fillTriangle(155, 58, 165, 58, 160, 65, acc);
  } else {
    for (int i = 0; i < 3; i++) { g.setTextColor(accD); g.drawChar('-', mx[i], y0, 7); g.drawChar('-', kx[i], y0, 7); }
  }
  g.pushSprite(0, Y_FREQ);
}

// ------------------------------ mode / DSP row -------------------------------
void drawModeRow() {
  tft.fillRect(0, Y_MODE, 320, 38, C_BG);
  String m = linkOK ? modeName() : String("---");
  const uint16_t acc = On_Air ? C_MAG : C_CYAN;

  const int bx = 6, by = Y_MODE + 2, bw = 88, bh = 34;
  tft.fillRoundRect(bx, by, bw, bh, 6, lerp565(C_BG, acc, 34));
  tft.drawRoundRect(bx, by, bw, bh, 6, acc);

  const GFXfont *fnt = &Orbitron_Light_32;
  if (inkWidth(fnt, m.c_str()) > bw - 14) fnt = &Orbitron_Light_24;      // e.g. "CWR" needs the smaller font
  // ink box centred in the chip, horizontally and vertically
  glowTextAt(tft, m.c_str(), bx + bw / 2, by + bh / 2 + capHeight(fnt) / 2, 1, acc, C_CYAN_G, fnt);

  tft.setFreeFont(NULL);
  static const char *AGC_TXT[4] = {"AGC AUTO", "AGC FAST", "AGC SLOW", "AGC OFF"};
  static const char *PWR_TXT[4] = {"PWR HIGH", "PWR L3", "PWR L2", "PWR L1"};
  chip(tft, 102, Y_MODE + 8, 78, 22, linkOK ? AGC_TXT[agcMode & 3] : "AGC --", linkOK,
       (agcMode == 3) ? C_AMB : C_CYAN);                       // AGC off = S-meter stops working: amber
  chip(tft, 186, Y_MODE + 8, 36, 22, "NB", linkOK && nbOn, C_CYAN);
  chip(tft, 228, Y_MODE + 8, 78, 22, linkOK ? PWR_TXT[txPwr & 3] : "PWR --", linkOK,
       (txPwr == 0) ? C_AMB : C_CYAN);                         // full power: amber
}

// ---------------------------------- S-meter ----------------------------------
void drawMeter(int lvl, int peak, uint32_t now) {
  TFT_eSprite &g = sprM;
  const bool tx = On_Air;
  const uint16_t acc  = tx ? C_MAG   : C_CYAN;
  const uint16_t accD = tx ? C_MAG_D : C_CYAN_D;

  g.fillSprite(C_BG);
  scanlines(g, 2, 2, 316, METER_H - 4);
  panelFrame(g, 0, 0, 320, METER_H, 8, accD);
  g.drawFastHLine(8, 0, 30, acc);
  g.drawFastHLine(282, METER_H - 1, 30, acc);

  // small readout, top-left, well above the bars (built-in 16 px font, drawn twice for a bolder look)
  String rd = !linkOK ? String("--") : (tx ? String("TX") : levelToString(lvl));
  g.setFreeFont(NULL);
  g.setTextDatum(TL_DATUM);
  g.setTextColor(linkOK ? acc : accD);
  g.drawString(rd, 14, 6, 2);
  g.drawString(rd, 15, 6, 2);

  g.setTextColor(C_DIM);
  g.setTextDatum(TR_DATUM);
  g.drawString(tx ? "TRANSMIT" : "SIGNAL", 306, 6, 1);

  const int BX = 18, PITCH = 19, SW = 16, BASE = 64;
  const int chase = (int)((now / 45) % 22);
  for (int i = 0; i < 15; i++) {
    int h = 14 + (i * 22) / 14;                       // ramp: 14 .. 36 px
    int x = BX + i * PITCH, top = BASE - h;
    uint16_t col = (i < 9) ? lerp565(C_CYAN, C_GRN, (uint8_t)(i * 255 / 8))
                           : lerp565(C_AMB, C_MAG, (uint8_t)((i - 9) * 255 / 5));
    bool on = false;
    if (!linkOK) on = false;
    else if (tx) {                                    // chasing light while transmitting
      int d = chase - i;
      if (d >= 0 && d <= 2) { on = true; col = lerp565(C_MAG, C_MAG_D, (uint8_t)(d * 110)); }
    } else on = (i < lvl);
    g.fillRect(x, top, SW, h, on ? col : C_UNLIT);
    if (on) g.drawFastHLine(x, top, SW, lerp565(col, C_WHITE, 140));
  }
  if (linkOK && !tx && peak > 0 && peak <= 15) {
    int i = peak - 1;
    g.fillRect(BX + i * PITCH, BASE - (14 + (i * 22) / 14) - 5, SW, 2, C_WHITE);
  }

  g.drawFastHLine(BX, BASE + 2, 14 * PITCH + SW, C_GRID);
  g.setTextColor(C_DIM);
  g.setTextDatum(TC_DATUM);
  const int lv[8] = {1, 3, 5, 7, 9, 11, 13, 15};
  const char *lb[8] = {"1", "3", "5", "7", "9", "+20", "+40", "+60"};
  for (int k = 0; k < 8; k++)
    g.drawString(lb[k], BX + (lv[k] - 1) * PITCH + SW / 2, BASE + 7, 1);
  g.setTextDatum(TL_DATUM);
  g.pushSprite(0, Y_METER);
}

// -------------------------------- animation / render -------------------------
void animate(uint32_t now) {
  if (now - sAnimT < 30) return;
  sAnimT = now;
  float target = linkOK && !On_Air ? (float)sLevel : 0.0f;
  if (target > sDisp) sDisp += (target - sDisp) * 0.55f + 0.05f;   // fast attack
  else                sDisp -= 0.28f;                                // slow decay
  if (sDisp < 0) sDisp = 0;
  if (sDisp > 15) sDisp = 15;
  int d = (int)(sDisp + 0.5f);
  if (d >= sPeak) { sPeak = d; sPeakT = now; }
  else if (now - sPeakT > 900 && now - sPeakStep > 110) { sPeakStep = now; if (sPeak > 0) sPeak--; }
}

void render(uint32_t now) {
  uint32_t h = (VFO1 == "a" ? 1 : 2) | (Split ? 4 : 0) | (On_Air ? 8 : 0) | (linkOK ? 16 : 0);
  if (h != sigH) { sigH = h; drawHeader(); setLed(On_Air); }

  String mn = modeName();
  uint32_t m = 0;
  for (size_t i = 0; i < mn.length(); i++) m = m * 31 + (uint8_t)mn[i];
  m ^= ((uint32_t)(agcMode & 3) << 24) | (nbOn ? 0x04000000u : 0) | ((uint32_t)(txPwr & 3) << 27) |
       (linkOK ? 0x20000000u : 0) | (On_Air ? 0x40000000u : 0);
  if (m != sigM) { sigM = m; drawModeRow(); }

  uint8_t fs = (On_Air ? 2 : 0) | (linkOK ? 1 : 0);
  if (frequency_int != lastF || fs != lastFs) { lastF = frequency_int; lastFs = fs; drawFreq(); }

  int lvl = (int)(sDisp + 0.5f);
  uint32_t ms = (lvl << 8) | (sPeak << 16) | (On_Air ? 1 : 0) | (linkOK ? 2 : 0);
  static uint32_t lastTxAnim = 0;
  bool txAnim = On_Air && now - lastTxAnim > 45;
  if (ms != sigMeter || txAnim) {
    sigMeter = ms;
    if (txAnim) lastTxAnim = now;
    drawMeter(lvl, sPeak, now);
  }
}

void forceRedraw() { sigH = sigM = sigMeter = ~0u; lastF = ~0UL; lastFs = 255; }

// ------------------------------------ setup ----------------------------------
void splash() {
  tft.fillScreen(C_BG);
  glowTextAt(tft, "FT818", 160, 100, 1, C_CYAN, C_CYAN_G, &Orbitron_Light_32);
  tft.setFreeFont(NULL);
  tft.setTextColor(C_DIM);
  tft.setTextDatum(TC_DATUM);
  tft.drawString("CAT DISPLAY  //  CYD", 160, 126, 2);
#if DEMO_MODE
  tft.setTextColor(C_MAG);
  tft.drawString("DEMO MODE - simulated radio", 160, 190, 2);
#endif
  tft.drawRoundRect(60, 158, 200, 8, 3, C_CYAN_D);
  for (int i = 0; i <= 192; i += 8) {
    tft.fillRoundRect(64, 160, i, 4, 2, C_CYAN);
    delay(14);
  }
  tft.setTextDatum(TL_DATUM);
}

void setup() {
  Serial.begin(115200);
#if USE_RGB_LED
  pinMode(LED_R, OUTPUT); pinMode(LED_G, OUTPUT); pinMode(LED_B, OUTPUT);
  digitalWrite(LED_R, HIGH); digitalWrite(LED_G, HIGH); digitalWrite(LED_B, HIGH);
#endif
  tft.init();                              // TFT_eSPI switches the backlight on (TFT_BL)
  tft.setRotation(SCREEN_ROTATION);
  tft.invertDisplay(INVERT_COLORS);        // fixes inverted colours on many CYD panels
  tft.fillScreen(C_BG);

  sprF.setColorDepth(16);
  sprM.setColorDepth(16);
  if (!sprF.createSprite(320, 74) || !sprM.createSprite(320, METER_H)) {
    tft.setTextColor(C_RED);
    tft.drawString("Not enough RAM for sprites", 10, 100, 2);
    Serial.println("Sprite allocation failed");
    while (true) delay(1000);
  }

  splash();

#if DEMO_MODE
  radmode = "USB";
#else
  radio.begin(CAT_BAUD, CAT_RX_PIN, CAT_TX_PIN);
#endif

  tft.fillScreen(C_BG);
  forceRedraw();
}

void loop() {
  uint32_t now = millis();
  pollRadio(now);
  animate(now);
  render(now);
  delay(2);
}
