// ---------------------------------------------------------------------------
//  TFT_eSPI User_Setup.h for the ESP32-2432S028 "CYD" (Cheap Yellow Display)
//
//  Install: replace  <Arduino>/libraries/TFT_eSPI/User_Setup.h  with this file
//  (and make sure User_Setup_Select.h still includes <User_Setup.h>).
//
//  Panel: 2.8" ILI9341, 240x320, SPI on the HSPI pins.
//  Some newer batches (the USB-C ones) use an ST7789 panel instead:
//    -> comment out ILI9341_2_DRIVER, enable ST7789_DRIVER and TFT_INVERSION_ON.
// ---------------------------------------------------------------------------
#define USER_SETUP_ID 28032

#define ILI9341_2_DRIVER      // many CYD panels need the _2 variant
//#define ST7789_DRIVER       // <- alternative for ST7789 boards
//#define TFT_INVERSION_ON    // <- ST7789 boards usually need this
//#define TFT_RGB_ORDER TFT_BGR // enable if red and blue are swapped

#define TFT_WIDTH  240
#define TFT_HEIGHT 320

#define TFT_MISO 12
#define TFT_MOSI 13
#define TFT_SCLK 14
#define TFT_CS   15
#define TFT_DC    2
#define TFT_RST  -1           // tied to the ESP32 EN pin
#define TFT_BL   21
#define TFT_BACKLIGHT_ON HIGH

#define USE_HSPI_PORT         // the display is on HSPI; touch uses its own bus

// Fonts used by the sketch
#define LOAD_GLCD
#define LOAD_FONT2            // 16 px, used for labels and chips
#define LOAD_FONT4
#define LOAD_FONT7            // 48 px seven-segment digits (frequency)
#define LOAD_GFXFF            // Orbitron free fonts
#define SMOOTH_FONT

#define SPI_FREQUENCY       40000000   // raise to 55000000 if stable on your unit
#define SPI_READ_FREQUENCY  20000000

// The touch controller is not used by this project, so TOUCH_CS is not set.
