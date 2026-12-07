/*
  FT818 CAT display for the ESP32-2432S028 ("CYD") - FT-991A style theme

  Based on "FT857-Web-browser-CAT-ESP32" by Ph. Lonc, F6CZV (TTGO T-Display).
  FT-857 CAT library derived from the work of James Buck, VE3BUX.
  This code is provided "as is", without any warranty. Use at your own risk.

  Display only: no touch, no Wi-Fi.

  SCREEN (320 x 240, landscape)
    top bar     FT-818 model label above the mode box
    blue band   big mode box, status label, big rounded italic frequency (red band while transmitting)
    meter       S-meter and PO (power) bar
    graph       scrolling signal history
    soft keys   AGC, NB, ATT, RF PWR with their values

  DATA SOURCES (FT-817/818 family)
    CAT commands : frequency + mode (0x03), RX status (0xE7: S-meter), TX status (0xF7: power, HI SWR)
    EEPROM reads : 0x55 VFO A/B, 0x57/0x58 AGC / NB / VOX, 0x59 band of each VFO, 0x79/0x7A TX power / SPLIT,
                   per-VFO record (ATT, IPO, CLAR, mode, frequency)   - memory map by KA7OEI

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
// The fonts used below (FreeSans...) are loaded by TFT_eSPI itself because LOAD_GFXFF is defined.
// Do NOT #include font files here: that gives "redefinition" errors.
#ifndef GFXFF
#define GFXFF 1          // font selector meaning "use the free font set with setFreeFont()"
#endif

// ------------------------------ board constants ------------------------------
#define LED_R        4          // RGB LED, active LOW
#define LED_G        16
#define LED_B        17
#define BTN_BOOT     0          // BOOT button, active LOW

// -------------------------------- colour palette -----------------------------
#define C565(r,g,b) ((uint16_t)((((r)&0xF8)<<8)|(((g)&0xFC)<<3)|(((b)&0xFF)>>3)))
#define C_BLACK     0x0000
#define C_WHITE     0xFFFF
#define C_BAND_TOP  C565(0,0,88)          // main band, receive
#define C_BAND_BOT  C565(30,76,240)
#define C_TX_TOP    C565(96,0,0)          // main band, transmit
#define C_TX_BOT    C565(236,44,30)
#define C_BLUE_TXT  C565(104,158,255)     // soft-key values, scale numbers
#define C_BLUE_DIM  C565(38,66,150)       // inactive flags
#define C_RED       C565(214,22,22)
#define C_AMBER     C565(255,176,0)
#define C_GRAY      C565(176,176,182)     // panel borders
#define C_GRID      C565(52,52,66)
#define C_LAV       C565(196,188,255)     // graph fill (top)
#define C_LAV_D     C565(52,48,150)       // graph fill (bottom)
#define C_BAR       C565(205,222,255)     // lit meter ticks up to S9
#define C_GREEN     C565(40,230,70)
#define C_KEY_TOP   C565(168,168,174)
#define C_KEY_BOT   C565(70,70,78)
#define C_KEY_VAL   C565(8,10,60)

// ----------------------------------- fonts -----------------------------------
// Rounded Helvetica-style fonts that ship with TFT_eSPI (loaded through its gfxfont.h when LOAD_GFXFF is set).
// The oblique cuts are already slanted, and their digits all have the same width.
#define F_BIG    (&FreeSansBoldOblique24pt7b)   // main frequency (scaled up 6/5)   digits 35 px high, advance 26
#define F_MID    (&FreeSansBoldOblique18pt7b)   // 100 / 10 Hz digits               digits 25 px high, advance 19
#define F_TINY   (&FreeSansBoldOblique9pt7b)    // meter scale numbers              13 px high, advance 10
#define F_MODE   (&FreeSansBold12pt7b)          // mode box (USB, LSB, FM ...)      caps 17 px high

// ---------------------------------- layout -----------------------------------
#define Y_TOP     0
#define H_TOP     15
#define Y_BAND    0
#define H_BAND    78
#define Y_METER   80
#define H_METER   58
#define Y_SCOPE   140
#define H_SCOPE   64
#define Y_KEYS    208
#define H_KEYS    31
#define HIST_N    152                     // graph samples, 2 px each

// -------------------------------- globals ------------------------------------
TFT_eSPI    tft       = TFT_eSPI();
TFT_eSprite sprTop    = TFT_eSprite(&tft);
TFT_eSprite sprBand   = TFT_eSprite(&tft);
TFT_eSprite sprMeter  = TFT_eSprite(&tft);
TFT_eSprite sprScope  = TFT_eSprite(&tft);
TFT_eSprite sprMask   = TFT_eSprite(&tft);   // scratch bitmap used to draw italic text

FT857D radio;

// radio state
bool    linkOK = false;
bool    On_Air = false, hiSwr = false;
String  radmode = "   ";
unsigned long frequency_int = 0;          // frequency in units of 10 Hz
uint8_t sLevel = 0;                       // 0..15  (S0..S9, S9+10 .. S9+60)
uint8_t poLevel = 0;                      // 0..15  TX power meter
bool    vfoB = false;                     // active VFO is B
uint8_t bandA = 0, bandB = 0;             // band index of each VFO (0..14)
uint8_t agcMode = 0;                      // 0 AUTO, 1 FAST, 2 SLOW, 3 OFF
bool    nbOn = false;
uint8_t txPwr = 0;                        // 0 HIGH, 1 L3, 2 L2, 3 L1
bool    attOn = false;

// meter / graph animation
float    sDisp = 0, poDisp = 0;
uint32_t sAnimT = 0, histT = 0;
uint8_t  histLvl[HIST_N];
uint8_t  histTx[HIST_N];
bool     scopeDirty = true;

// polling schedule
uint32_t tFast = 0, tMid = 0, tSlow = 0, tLink = 0;
uint8_t  failCount = 0;

// redraw signatures
uint32_t sigTop = ~0u, sigBand = ~0u, sigMeter = ~0u, sigKeys = ~0u;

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

String modeName() { String m = radmode; m.trim(); return m; }

static uint32_t hashStr(const String &s) {
  uint32_t h = 5381;
  for (size_t i = 0; i < s.length(); i++) h = h * 33 + (uint8_t)s[i];
  return h;
}

// ------------------------ italic text (sheared bitmap text) ------------------
// The fonts available in TFT_eSPI are upright. To get the slanted look of the FT-991A screen, text is first
// drawn into a small scratch sprite (sprMask) and then copied pixel by pixel with a horizontal shear.
// (No custom struct in any signature: the Arduino IDE's auto-generated prototypes would not see it.)
#define SLANT_DIV 5                       // 1 px of shear per 5 px of height (about 11 degrees)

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

static int capHeight(const GFXfont *f) { return -f->glyph['H' - f->first].yOffset; }

// copy a region of the mask into dst (top-left at x,y), sheared, scaled by num/den, optionally bold
static int shearCopy(TFT_eSPI &dst, int mL, int mT, int mW, int mH, int x, int y,
                     int num, int den, uint16_t col, bool bold) {
  const int dw = mW * num / den, dh = mH * num / den;
  for (int dy = 0; dy < dh; dy++) {
    const int sy = mT + dy * den / num;
    const int sh = (dh - 1 - dy) / SLANT_DIV;
    for (int dx = 0; dx < dw; dx++) {
      const int sx = mL + dx * den / num;
      if (sprMask.readPixel(sx, sy)) {
        dst.drawPixel(x + dx + sh, y + dy, col);
        if (bold) dst.drawPixel(x + dx + sh + 1, y + dy, col);
      }
    }
  }
  return dw;
}

// italic text with a built-in font (1, 2, 4 ...). (x,y) = top-left of the text box. Returns the width.
static int italicBuiltin(TFT_eSPI &dst, const char *s, int x, int y, int font, uint16_t col, bool bold) {
  sprMask.fillSprite(C_BLACK);
  sprMask.setFreeFont(NULL);
  sprMask.setTextDatum(TL_DATUM);
  sprMask.setTextColor(C_WHITE, C_BLACK);
  sprMask.drawString(s, 0, 0, font);
  const int w = sprMask.textWidth(s, font);
  const int h = sprMask.fontHeight(font);
  return shearCopy(dst, 0, 0, w, h, x, y, 1, 1, col, bold);
}

// text with a free font, positioned by its real ink box. align: 0 = ax is the left edge, 1 = centre, 2 = right edge.
// baseline = y of the text baseline.
static void gfxTextAt(TFT_eSPI &dst, const char *s, int ax, int baseline, int align, const GFXfont *f, uint16_t col) {
  int l, r, ab;
  measureInk(f, s, l, r, ab);
  int x0 = ax - l;                                   // ink left edge at ax
  if (align == 1) x0 = ax - (l + r) / 2;             // ink centred on ax
  if (align == 2) x0 = ax - r;                       // ink right edge at ax
  dst.setFreeFont(f);
  dst.setTextColor(col);
#ifdef L_BASELINE
  dst.setTextDatum(L_BASELINE);
  dst.drawString(s, x0, baseline, GFXFF);
#else
  dst.setTextDatum(TL_DATUM);
  dst.drawString(s, x0, baseline - ab, GFXFF);
#endif
  dst.setTextDatum(TL_DATUM);
}

// a string drawn one glyph per fixed-width cell (digits never shift as values change); the ink of each glyph is
// centred in its cell. Returns the x of the end of the string.
static int cellStringWidth(const char *s, int cellW, int dotW) {
  int w = 0;
  for (; *s; s++) w += (*s == '.') ? dotW : cellW;
  return w;
}

static int drawCellString(TFT_eSPI &dst, const char *s, int x0, int baseline, const GFXfont *f,
                          int cellW, int dotW, uint16_t col) {
  int x = x0;
  for (; *s; s++) {
    char one[2] = {*s, 0};
    const int cw = (*s == '.') ? dotW : cellW;
    gfxTextAt(dst, one, x + cw / 2, baseline, 1, f, col);
    x += cw;
  }
  return x;
}

// ---- big digits: the largest font is scaled up num/den with bilinear smoothing, so the rounded curves stay smooth.
// The glyph is drawn into the scratch sprite, then each destination pixel blends `col` over what is already in dst
// (the blue gradient), with coverage taken from the scaled mask.
static void smoothCopy(TFT_eSprite &dst, int mL, int mT, int mW, int mH, int x, int y, int num, int den, uint16_t col) {
  const int dw = mW * num / den, dh = mH * num / den;
  for (int dy = -1; dy <= dh; dy++) {
    const float fy = (dy + 0.5f) * den / num - 0.5f;
    const int y0 = (int)floorf(fy);
    const float ay = fy - y0;
    for (int dx = -1; dx <= dw; dx++) {
      const float fx = (dx + 0.5f) * den / num - 0.5f;
      const int x0 = (int)floorf(fx);
      const float ax = fx - x0;
      const float c00 = sprMask.readPixel(mL + x0,     mT + y0)     ? 1.0f : 0.0f;
      const float c10 = sprMask.readPixel(mL + x0 + 1, mT + y0)     ? 1.0f : 0.0f;
      const float c01 = sprMask.readPixel(mL + x0,     mT + y0 + 1) ? 1.0f : 0.0f;
      const float c11 = sprMask.readPixel(mL + x0 + 1, mT + y0 + 1) ? 1.0f : 0.0f;
      float a = (c00 * (1 - ax) + c10 * ax) * (1 - ay) + (c01 * (1 - ax) + c11 * ax) * ay;
      if (a <= 0.02f) continue;
      a = a * a * (3.0f - 2.0f * a);                      // smoothstep: slightly crisper edge
      const int px = x + dx, py = y + dy;
      dst.drawPixel(px, py, lerp565(dst.readPixel(px, py), col, (uint8_t)(a * 255.0f)));
    }
  }
}

static void gfxCellScaled(TFT_eSprite &dst, char ch, int cellX, int cellW, int baseline,
                          const GFXfont *f, int num, int den, uint16_t col) {
  // Use the actual glyph bitmap and bounds, including pixels below the baseline.
  // Drawing directly into the mask avoids TFT_eSPI text-datum offsets.
  const uint8_t c = (uint8_t)ch;
  if (c < f->first || c > f->last) return;
  const GFXglyph &glyph = f->glyph[c - f->first];
  const int inkW = glyph.width, inkH = glyph.height;
  if (!inkW || !inkH) return;
  const int pad = 3;
  sprMask.fillSprite(C_BLACK);
  for (int yy = 0; yy < inkH; yy++) {
    for (int xx = 0; xx < inkW; xx++) {
      const uint32_t bit = (uint32_t)yy * inkW + xx;
      const uint8_t bits = pgm_read_byte(f->bitmap + glyph.bitmapOffset + (bit >> 3));
      if (bits & (0x80 >> (bit & 7))) sprMask.drawPixel(pad + xx, pad + yy, C_WHITE);
    }
  }
  const int dw = inkW * num / den;
  const int y = baseline + (int)floorf((float)glyph.yOffset * num / den);
  smoothCopy(dst, pad, pad, inkW, inkH, cellX + (cellW - dw) / 2, y, num, den, col);
}

static void drawCellStringScaled(TFT_eSprite &dst, const char *s, int x0, int baseline, const GFXfont *f,
                                 int num, int den, int cellW, int dotW, uint16_t col) {
  int x = x0;
  for (; *s; s++) {
    const int cw = (*s == '.') ? dotW : cellW;
    gfxCellScaled(dst, *s, x, cw, baseline, f, num, den, col);
    x += cw;
  }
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
  vfoB = ((now / 9000) % 2);
  On_Air = ((now / 1000) % 30) >= 26;      // simulated TX every 30 s for 4 s
  hiSwr = On_Air && ((now / 700) % 2);
  if (!On_Air) { sLevel = constrain((int)sLevel + (int)random(-2, 3), 0, 15); poLevel = 0; }
  else { sLevel = 0; poLevel = constrain((int)poLevel + (int)random(-1, 2), 6, 13); }
  agcMode = (now / 7000) % 4;
  nbOn = (now / 5000) % 2;
  txPwr = (now / 11000) % 4;
  attOn = (now / 8000) % 2;
}
#else
void pollFast() {                          // TX state (+ power, HI SWR) and S-meter
  static bool checkTx = true;              // while receiving, TX status is checked every other call: the S-meter
                                           // (the part you watch) gets about twice as many updates
  if (On_Air || checkTx) {
    const byte t = radio.getTxStatus();
    On_Air = (t != 0xFF);                  // 0xFF = receiving (or no answer)
    if (On_Air) {
      poLevel = t & 0x0F;
      hiSwr = (t & 0x40) != 0;
      sLevel = 0;
      checkTx = true;
      return;
    }
    hiSwr = false;
    poLevel = 0;
  }
  const byte r = radio.getRxStatus();
  if (r != 0xFF) sLevel = r & 0x0F;
  checkTx = !checkTx;
}

void pollMid() {                           // frequency + mode (single CAT query)
  unsigned long f = radio.getFreqMode();
  String m = radio.lastMode();
  bool ok = (m != "UNK") && f > 0 && f < 50000000UL;   // garbage / timeout -> no answer
  if (ok) {
    failCount = 0;
    linkOK = true;
    frequency_int = f;
    radmode = m;
  } else if (++failCount >= 3) {           // tolerate a couple of missed replies
    linkOK = false;
    failCount = 3;
  }
}

void pollSlowA() {                         // global settings (FT-817 memory map, KA7OEI)
  byte a, b;
  radio.readEEPROMPair(0x55, a, b);  vfoB = a & 0x01;
  radio.readEEPROMPair(0x57, a, b);  agcMode = a & 0x03;  nbOn = a & 0x20;
  radio.readEEPROMPair(0x59, a, b);  bandA = a & 0x0F;    bandB = (a >> 4) & 0x0F;
  radio.readEEPROMPair(0x79, a, b);  txPwr = a & 0x03;
}

// ATT lives in the per-VFO record of the active VFO and band. NOTE: the radio keeps the working copy of
// that record in RAM and only writes it to memory when the VFO or band is switched, so ATT follows a change with a
// delay (see the BOOT-button sync below).
void pollSlowB() {
  if (bandA > 14 || bandB > 14) return;
  const unsigned int rec = vfoB ? (0x203 + 26U * bandB) : (0x7D + 26U * bandA);
  byte a, b;
  radio.readEEPROMPair(rec + 2, a, b);
  attOn = a & 0x10;
  static int lastA = -1;
  if (a != lastA) { lastA = a; Serial.printf("record 0x%03X byte 2 = 0x%02X  (ATT %d)\n", rec + 2, a, attOn); }
}

// Makes the radio store its current ATT: switching the VFO writes the working copy to memory, and
// switching back returns to where we were. Triggered by the BOOT button. Receive only, VFO mode only.
void syncRecords() {
  if (!linkOK || On_Air) return;
  Serial.println("sync: switching VFO A/B twice so the radio stores its current ATT");
  radio.switchVFO();  delay(250);
  radio.switchVFO();  delay(350);
  pollMid();  pollSlowA();  pollSlowB();
}
#endif

#if DEMO_MODE
void syncRecords() {}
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
  if (now - tFast >= 70)  { tFast = now; pollFast(); }          // S-meter: about 14 readings per second
  if (now - tMid  >= 300) { tMid  = now; pollMid();  }
  if (now - tSlow >= 1000) { tSlow = now; pollSlowA(); pollSlowB(); }
#endif
}

// ---------------------------------- top bar ----------------------------------
void drawTop() {
  // The frequency band owns this entire area. Do not overwrite it with sprTop.
}

// ------------------------------- blue frequency band -------------------------
void drawBand() {
  TFT_eSprite &g = sprBand;
  const uint16_t top = On_Air ? C_TX_TOP : C_BAND_TOP;
  const uint16_t bot = On_Air ? C_TX_BOT : C_BAND_BOT;
  for (int y = 0; y < H_BAND; y++) g.drawFastHLine(0, y, 320, lerp565(top, bot, (uint8_t)(y * 255 / (H_BAND - 1))));

  // left column: big mode box and status label
  const String m = linkOK ? modeName() : String("---");
  const int bx = 5, by = 24, bw = 52, bh = 28;
  // Model label: same bold oblique font family as the VFO digits.
  gfxTextAt(g, "FT-818", bx, 17, 0, F_TINY, C_WHITE);
  g.fillRoundRect(bx, by, bw, bh, 7, C_BLACK);
  g.drawRoundRect(bx, by, bw, bh, 7, C_WHITE);
  gfxTextAt(g, m.c_str(), bx + bw / 2, by + (bh + capHeight(F_MODE)) / 2, 1, F_MODE, C_WHITE);

  // Status box: disconnected, receiving, or transmitting.
  const char *st = !linkOK ? "NO LINK" : (On_Air ? (hiSwr ? "HI-SWR" : "TX") : "RX");
  const bool receiving = linkOK && !On_Air;
  const bool normalStatus = linkOK && !(On_Air && hiSwr);
  if (normalStatus) {
    const uint16_t bg = receiving ? C565(36,89,216) : C_RED;
    g.fillRoundRect(5, 55, 52, 20, 7, bg);
    g.drawRoundRect(5, 55, 52, 20, 7, C_WHITE);
    gfxTextAt(g, st, 31, 55 + (20 + capHeight(F_TINY)) / 2,
              1, F_TINY, receiving ? C_WHITE : C_BLACK);
  } else {
    g.fillRoundRect(5, 55, 52, 20, 7, C_RED);
    g.drawRoundRect(5, 55, 52, 20, 7, C_WHITE);
    g.setFreeFont(NULL);
    g.setTextDatum(MC_DATUM);
    g.setTextColor(C_WHITE, C_RED);
    g.drawString(st, 31, 65, 1);
    g.drawString(st, 32, 65, 1);
    g.setTextDatum(TL_DATUM);
  }

  // frequency: big rounded italic digits in fixed cells, right-aligned like the FT-991A;
  // 100 Hz / 10 Hz digits at the right edge
  const int baseline = 53, cellW = 32, dotW = 14;  // centred in the expanded frequency area
  char fs[16];
  if (linkOK) snprintf(fs, sizeof fs, "%lu.%03lu", frequency_int / 100000UL, (frequency_int / 100UL) % 1000UL);
  else        snprintf(fs, sizeof fs, "--.---");
  const int smallCell = 20, smallX = 312 - 2 * smallCell;
  const int x0 = smallX - 3 - cellStringWidth(fs, cellW, dotW);
  drawCellStringScaled(g, fs, x0, baseline, F_BIG, 6, 5, cellW, dotW, C_WHITE);
  if (linkOK) {
    char sm[4]; snprintf(sm, sizeof sm, "%02lu", frequency_int % 100UL);
    drawCellString(g, sm, smallX, baseline, F_MID, smallCell, smallCell, C_WHITE);
  }
  // White VFO underline, inset from the black meter area.
  g.fillRect(64, H_BAND - 6, 248, 2, C_WHITE);
  g.pushSprite(0, Y_BAND);
}

// ---------------------------------- S / PO meter -----------------------------
static int sX(int L) {                      // x position of S-meter level L (0..15)
  if (L <= 0) return 40;
  if (L <= 9) return 44 + (L - 1) * 14;     // S1 .. S9
  return 156 + (L - 9) * 23;                // S9+10 .. S9+60
}

static void tickText(TFT_eSPI &g, const char *t, int cx, int baseline, uint16_t col) {
  gfxTextAt(g, t, cx, baseline, 1, F_TINY, col);
}

// Nominal selected RF power, on the requested 5 W display scale.
static float selectedPowerW() {
  static const float watts[4] = {5.0f, 2.5f, 1.0f, 0.5f};
  return watts[txPwr & 3];
}

void drawMeter(int sl, int poPixels) {
  TFT_eSprite &g = sprMeter;
  g.fillSprite(C_BLACK);
  g.drawRoundRect(0, 0, 320, H_METER, 7, C_GRAY);

  // ---- S row
  italicBuiltin(g, "S", 11, 2, 2, C_WHITE, true);
  const char *sl_txt[5] = {"1", "3", "5", "7", "9"};
  for (int k = 0; k < 5; k++) tickText(g, sl_txt[k], sX(1 + 2 * k), 16, C_WHITE);
  tickText(g, "+20", sX(11), 16, C_BLUE_TXT);
  tickText(g, "+40", sX(13), 16, C_BLUE_TXT);
  tickText(g, "+60", sX(15), 16, C_BLUE_TXT);                 // (no "dB": the bold digits need the room)
  if (linkOK && !On_Air) {
    for (int x = 40; x <= sX(sl); x += 4) g.fillRect(x, 17, 3, 9, (x <= sX(9)) ? C_BAR : C_RED);
  }
  g.drawFastHLine(40, 26, sX(15) - 40 + 6, C_WHITE);
  for (int L = 1; L <= 15; L++) g.drawFastVLine(sX(L), 27, (L % 2) ? 3 : 2, C_GRAY);

  // ---- PO row (nominal selected RF power, not a calibrated wattmeter)
  italicBuiltin(g, "PO", 8, 28, 2, C_WHITE, true);
  if (linkOK && On_Air) {
    const int xe = 40 + poPixels;
    for (int x = 40; x < xe; x += 4) g.fillRect(x, 31, min(3, xe - x), 8, (x <= 40 + 200) ? C_BAR : C_RED);
  }
  g.drawFastHLine(40, 39, 262, C_WHITE);
  const char *pw[6] = {"0", "1", "2", "3", "4", "5W"};
  for (int w = 0; w < 6; w++) {
    const int x = 40 + w * 52;
    g.drawFastVLine(x, 40, 2, C_GRAY);
    tickText(g, pw[w], x, 53, C_WHITE);
  }
  g.pushSprite(0, Y_METER);
}

// ---------------------------- scrolling signal history -----------------------
void drawScope() {
  TFT_eSprite &g = sprScope;
  g.fillSprite(C_BLACK);
  g.drawRoundRect(0, 0, 320, H_SCOPE, 7, C_GRAY);

  const int gx0 = 6, gx1 = 313, gy0 = 6, gy1 = H_SCOPE - 6;
  const int ph = gy1 - gy0;
  for (int x = gx0; x <= gx1; x += 38) g.drawFastVLine(x, gy0, ph, C_GRID);
  for (int k = 0; k <= 3; k++) g.drawFastHLine(gx0, gy0 + k * ph / 3, gx1 - gx0, C_GRID);

  for (int i = 0; i < HIST_N; i++) {
    const int x = gx1 - 1 - (HIST_N - 1 - i) * 2;
    const int h = histLvl[i] * ph / 15;
    if (h <= 0) continue;
    const uint8_t t = (uint8_t)(h * 255 / ph);
    const uint16_t col = histTx[i] ? lerp565(C565(100, 8, 8), C565(255, 120, 100), t) : lerp565(C_LAV_D, C_LAV, t);
    g.fillRect(x, gy1 - h, 2, h, col);
    g.drawFastHLine(x, gy1 - h, 2, C_WHITE);
  }

  // dashed cursor at the newest sample, like the [R] / [T] markers of the FT-991A scope
  const uint16_t cc = On_Air ? C_RED : C_GREEN;
  const int cx = gx1 - 1;
  for (int y = gy0; y < gy1; y += 4) g.drawFastVLine(cx, y, 2, cc);
  g.setFreeFont(NULL);
  g.setTextDatum(TR_DATUM);
  g.setTextColor(cc);
  // Place the captions just below the top horizontal grid line.
  const int captionY = gy0 + 2;
  g.setTextColor(C_BLUE_DIM);
  g.setTextDatum(TL_DATUM);
  g.drawString("SIGNAL HISTORY", gx0 + 3, captionY, 1);
  g.pushSprite(0, Y_SCOPE);
}

// ------------------------------------ soft keys ------------------------------
static void softKey(int x, int y, int w, int h, const char *label, const char *value, uint16_t valCol) {
  // More dimensional FT-991A-inspired soft key: dark drop shadow, chrome
  // bezel, glossy metal title strip and a deep, softly highlighted value well.
  const uint16_t shadow   = C565(0, 0, 0);
  const uint16_t chromeHi = C565(250, 250, 255);
  const uint16_t chromeMd = C565(145, 148, 158);
  const uint16_t chromeLo = C565(38, 40, 48);
  const uint16_t faceTop  = C565(205, 207, 214);
  const uint16_t faceBot  = C565(66, 69, 80);
  const uint16_t wellTop  = C565(23, 25, 39);
  const uint16_t wellBot  = C565(0, 0, 8);
  const uint16_t violet   = C565(176, 150, 255);
  const uint16_t violetHi = C565(224, 214, 255);

  // Drop shadow and stepped outer frame.
  tft.fillRoundRect(x + 2, y + 2, w, h, 5, shadow);
  tft.fillRoundRect(x, y, w, h, 5, chromeLo);
  tft.drawRoundRect(x, y, w, h, 5, chromeHi);
  tft.drawRoundRect(x + 1, y + 1, w - 2, h - 2, 4, chromeMd);

  // Metallic title panel, with a bright top reflection and darker lower edge.
  const int ix = x + 3, iw = w - 6;
  const int titleY = y + 3, titleH = 12;
  for (int r = 0; r < titleH; r++) {
    uint16_t c = lerp565(faceTop, faceBot, (uint8_t)(r * 255 / (titleH - 1)));
    tft.drawFastHLine(ix, titleY + r, iw, c);
  }
  tft.drawFastHLine(ix + 2, titleY, iw - 4, chromeHi);
  tft.drawFastHLine(ix, titleY + titleH - 1, iw, chromeLo);

  // Recessed glass-like value well.
  const int wellY = y + 16, wellH = h - 19;
  for (int r = 0; r < wellH; r++) {
    uint16_t c = lerp565(wellTop, wellBot, (uint8_t)(r * 255 / (wellH > 1 ? wellH - 1 : 1)));
    tft.drawFastHLine(ix, wellY + r, iw, c);
  }
  tft.drawFastHLine(ix + 1, wellY, iw - 2, C565(8, 10, 20));
  tft.drawFastHLine(ix + 1, y + h - 3, iw - 2, C565(76, 80, 104));

  // Label: dark offset gives the white lettering a crisp embossed edge.
  tft.setFreeFont(NULL);
  tft.setTextDatum(MC_DATUM);
  tft.setTextColor(C565(45, 45, 52));
  tft.drawString(label, x + w / 2 + 1, titleY + 6, 2);
  tft.setTextColor(C_WHITE);
  tft.drawString(label, x + w / 2, titleY + 5, 2);

  // Slight violet glow under the live value, then the sharp luminous text.
  uint16_t valueColor = (valCol == C_AMBER) ? C_AMBER : violet;
  tft.setTextColor(valueColor);
  tft.drawString(value, x + w / 2, wellY + wellH / 2 + 1, 1);
  tft.setTextColor((valCol == C_AMBER) ? C565(255, 220, 130) : violetHi);
  tft.drawString(value, x + w / 2, wellY + wellH / 2, 1);
  tft.setTextDatum(TL_DATUM);
}
void drawKeys() {
  static const char *AGC_TXT[4] = {"AUTO", "FAST", "SLOW", "OFF"};
  static const char *PWR_TXT[4] = {"HIGH", "L3", "L2", "L1"};
  const int w = 72, gap = 8, x0 = 4, h = H_KEYS;
  const bool ok = linkOK;
  softKey(x0 + 0 * (w + gap), Y_KEYS, w, h, "AGC", ok ? AGC_TXT[agcMode & 3] : "--", (ok && agcMode == 3) ? C_AMBER : C_BLUE_TXT);
  softKey(x0 + 1 * (w + gap), Y_KEYS, w, h, "NB", ok ? (nbOn ? "ON" : "OFF") : "--", C_BLUE_TXT);
  softKey(x0 + 2 * (w + gap), Y_KEYS, w, h, "ATT", ok ? (attOn ? "ON" : "OFF") : "--", C_BLUE_TXT);
  softKey(x0 + 3 * (w + gap), Y_KEYS, w, h, "RF PWR", ok ? PWR_TXT[txPwr & 3] : "--", C_BLUE_TXT);
}

// -------------------------------- animation / render -------------------------
void animate(uint32_t now) {
  if (now - sAnimT >= 20) {
    sAnimT = now;
    const float st = (linkOK && !On_Air) ? (float)sLevel : 0.0f;
    if (st > sDisp) sDisp += (st - sDisp) * 0.85f + 0.10f;     // attack: almost immediate
    else            sDisp -= 0.45f;                            // release: about 0.7 s from full scale
    if (sDisp < 0) sDisp = 0;
    if (sDisp > 15) sDisp = 15;
    const float pt = (linkOK && On_Air) ? selectedPowerW() * 3.0f : 0.0f;
    poDisp = pt;
    if (poDisp < 0) poDisp = 0;
    if (poDisp > 15) poDisp = 15;
  }
  if (now - histT >= 100) {                                   // new graph sample (15 s of history)
    histT = now;
    memmove(histLvl, histLvl + 1, HIST_N - 1);
    memmove(histTx, histTx + 1, HIST_N - 1);
    histLvl[HIST_N - 1] = linkOK ? (uint8_t)((On_Air ? poDisp : sDisp) + 0.5f) : 0;
    histTx[HIST_N - 1] = (linkOK && On_Air) ? 1 : 0;
    scopeDirty = true;
  }
}

void render(uint32_t now) {
  uint32_t sT = (vfoB ? 1 : 0) | (linkOK ? 2 : 0);
  if (sT != sigTop) { sigTop = sT; drawTop(); }

  uint32_t sB = (uint32_t)frequency_int * 31u + hashStr(radmode) * 17u + (On_Air ? 1 : 0) + (hiSwr ? 2 : 0) + (linkOK ? 4 : 0);
  if (sB != sigBand) { sigBand = sB; drawBand(); setLed(On_Air); }

  const int sl = (int)(sDisp + 0.5f), po = (int)(poDisp * (260.0f / 15.0f) + 0.5f);
  uint32_t sM = (sl << 8) | (po << 16) | (On_Air ? 1 : 0) | (linkOK ? 2 : 0);
  static uint32_t lastMeter = 0;                             // at most one meter redraw every 25 ms
  if (sM != sigMeter && now - lastMeter >= 25) { lastMeter = now; sigMeter = sM; drawMeter(sl, po); }

  if (scopeDirty) { scopeDirty = false; drawScope(); }

  uint32_t sK = agcMode | (nbOn ? 4 : 0) | (attOn ? 8 : 0) | (txPwr << 4) | (linkOK ? 0x40 : 0);
  if (sK != sigKeys) { sigKeys = sK; drawKeys(); }
}

void forceRedraw() { sigTop = sigBand = sigMeter = sigKeys = ~0u; scopeDirty = true; }

// ------------------------------------ setup ----------------------------------
void splash() {
  tft.fillScreen(C_BLACK);
  TFT_eSprite &g = sprBand;
  for (int y = 0; y < H_BAND; y++) g.drawFastHLine(0, y, 320, lerp565(C_BAND_TOP, C_BAND_BOT, (uint8_t)(y * 255 / (H_BAND - 1))));
  gfxTextAt(g, "FT818", 160, 40, 1, F_BIG, C_WHITE);
  g.pushSprite(0, 70);

  tft.setFreeFont(NULL);
  tft.setTextDatum(TC_DATUM);
  tft.setTextColor(C_BLUE_TXT);
  tft.drawString("CAT DISPLAY  //  CYD", 160, 128, 2);
#if DEMO_MODE
  tft.setTextColor(C_AMBER);
  tft.drawString("DEMO MODE - simulated radio", 160, 190, 2);
#endif
  tft.drawRoundRect(60, 160, 200, 8, 3, C_GRAY);
  for (int i = 0; i <= 192; i += 8) {
    tft.fillRoundRect(64, 162, i, 4, 2, C_WHITE);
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
  pinMode(BTN_BOOT, INPUT_PULLUP);

  tft.init();                              // TFT_eSPI switches the backlight on (TFT_BL)
  tft.setRotation(SCREEN_ROTATION);
  tft.invertDisplay(INVERT_COLORS);        // fixes inverted colours on many CYD panels
  tft.fillScreen(C_BLACK);

  sprTop.setColorDepth(16);   sprBand.setColorDepth(16);
  sprMeter.setColorDepth(16); sprScope.setColorDepth(16); sprMask.setColorDepth(16);
  if (!sprTop.createSprite(320, H_TOP)   || !sprBand.createSprite(320, H_BAND) ||
      !sprMeter.createSprite(320, H_METER) ||
      !sprScope.createSprite(320, H_SCOPE) || !sprMask.createSprite(96, 48)) {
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

  tft.fillScreen(C_BLACK);
  forceRedraw();
}

void handleButton(uint32_t now) {            // BOOT button (GPIO0): make the radio store ATT / IPO / CLAR, then re-read
  static bool was = false;
  static uint32_t t0 = 0;
  const bool down = (digitalRead(BTN_BOOT) == LOW);
  if (down && !was && now - t0 > 500) { t0 = now; syncRecords(); }
  was = down;
}

void loop() {
  uint32_t now = millis();
  handleButton(now);
  pollRadio(now);
  animate(now);
  render(now);
  delay(2);
}
