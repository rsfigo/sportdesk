#include <esp_task_wdt.h>
#include "touch.h"
#include <SPI.h>
#include <Preferences.h>
#include <XPT2046_Touchscreen.h>
#include "board_pins.h"
#include "display.h"

static SPIClass touchSPI(HSPI);
static XPT2046_Touchscreen xpt(XPT_CS, XPT_IRQ);

// Kalibrierung (gespeichert im NVS-Namespace "touch")
static struct {
  bool valid = false;
  bool swap = false;       // Roh-X/Y vertauscht (Touch ist 90 Grad gedreht verbaut)
  float ax = 0, bx = 0;    // Bildschirm-X = ax * rohU + bx
  float ay = 0, by = 0;    // Bildschirm-Y = ay * rohV + by
} cal;

static void loadCalib() {
  Preferences p;
  p.begin("touch", true);
  cal.valid = p.getBool("valid", false);
  cal.swap = p.getBool("swap", false);
  cal.ax = p.getFloat("ax", 0);
  cal.bx = p.getFloat("bx", 0);
  cal.ay = p.getFloat("ay", 0);
  cal.by = p.getFloat("by", 0);
  p.end();
}

static void saveCalib() {
  Preferences p;
  p.begin("touch", false);
  p.putBool("valid", cal.valid);
  p.putBool("swap", cal.swap);
  p.putFloat("ax", cal.ax);
  p.putFloat("bx", cal.bx);
  p.putFloat("ay", cal.ay);
  p.putFloat("by", cal.by);
  p.end();
}

void touch_init() {
  touchSPI.begin(XPT_SCK, XPT_MISO, XPT_MOSI, XPT_CS);
  xpt.begin(touchSPI);
  loadCalib();
  Serial.printf("Touch: Kalibrierung %s\n", cal.valid ? "geladen" : "fehlt");
}

bool touch_calibrated() { return cal.valid; }

bool touch_read(int16_t &x, int16_t &y) {
  if (!cal.valid || !xpt.touched()) return false;
  TS_Point p = xpt.getPoint();
  float u = cal.swap ? p.y : p.x;
  float v = cal.swap ? p.x : p.y;
  x = constrain((int)(cal.ax * u + cal.bx), 0, LCD_W - 1);
  y = constrain((int)(cal.ay * v + cal.by), 0, LCD_H - 1);
  return true;
}

// ---------- Kalibrierung ----------
static void drawCross(int x, int y, uint16_t c) {
  gfx->drawFastHLine(x - 15, y, 31, c);
  gfx->drawFastVLine(x, y - 15, 31, c);
  gfx->drawCircle(x, y, 7, c);
}

static bool captureRaw(int16_t &rx, int16_t &ry) {
  while (xpt.touched()) { if (esp_task_wdt_status(NULL) == ESP_OK) esp_task_wdt_reset(); delay(10); }   // erst loslassen
  delay(150);
  while (!xpt.touched()) { if (esp_task_wdt_status(NULL) == ESP_OK) esp_task_wdt_reset(); delay(10); }  // auf Druck warten
  delay(60);                          // Einschwingen
  long sx = 0, sy = 0;
  int n = 0;
  while (xpt.touched() && n < 40) {
    TS_Point p = xpt.getPoint();
    sx += p.x;
    sy += p.y;
    n++;
    delay(5);
  }
  while (xpt.touched()) { if (esp_task_wdt_status(NULL) == ESP_OK) esp_task_wdt_reset(); delay(10); }
  if (n < 6) return false;
  rx = sx / n;
  ry = sy / n;
  return true;
}

void touch_calibrate() {
  const uint16_t BG = gfx->color565(15, 18, 28), TXT = gfx->color565(240, 240, 245),
                 DIM = gfx->color565(140, 150, 170), CROSS = gfx->color565(255, 210, 60),
                 OK = gfx->color565(80, 220, 120), ERR = gfx->color565(220, 70, 90);
  const int M = 40;
  const int tx[4] = {M, LCD_W - 1 - M, LCD_W - 1 - M, M};
  const int ty[4] = {M, M, LCD_H - 1 - M, LCD_H - 1 - M};
  int16_t rx[4], ry[4];

  for (;;) {
    for (int i = 0; i < 4; i++) {
      gfx->fillScreen(BG);
      gfx->setTextColor(TXT);
      gfx->setTextSize(2);
      gfx->setCursor(130, 110);
      gfx->print("Touch-Kalibrierung");
      gfx->setTextSize(1);
      gfx->setTextColor(DIM);
      gfx->setCursor(128, 140);
      gfx->print("Tippe genau auf die Mitte des Kreuzes");
      gfx->setCursor(128, 154);
      gfx->print("(am besten mit Fingernagel oder Stift)");
      gfx->setCursor(210, 180);
      gfx->printf("Punkt %d / 4", i + 1);
      drawCross(tx[i], ty[i], CROSS);
      while (!captureRaw(rx[i], ry[i])) if (esp_task_wdt_status(NULL) == ESP_OK) esp_task_wdt_reset();
      drawCross(tx[i], ty[i], OK);
      delay(250);
    }

    float dxOfRawX = fabsf((rx[1] + rx[2]) - (rx[0] + rx[3]));
    float dxOfRawY = fabsf((ry[1] + ry[2]) - (ry[0] + ry[3]));
    bool swap = dxOfRawY > dxOfRawX;
    auto U = [&](int i) { return (float)(swap ? ry[i] : rx[i]); };
    auto V = [&](int i) { return (float)(swap ? rx[i] : ry[i]); };
    float left = (U(0) + U(3)) / 2, right = (U(1) + U(2)) / 2;
    float top = (V(0) + V(1)) / 2, bottom = (V(2) + V(3)) / 2;

    if (fabsf(right - left) < 300 || fabsf(bottom - top) < 300) {
      gfx->fillScreen(BG);
      gfx->setTextColor(ERR);
      gfx->setTextSize(2);
      gfx->setCursor(100, 125);
      gfx->print("Ungenau - bitte nochmal");
      delay(1500);
      continue;
    }
    cal.swap = swap;
    cal.ax = (float)(tx[1] - tx[0]) / (right - left);
    cal.bx = tx[0] - cal.ax * left;
    cal.ay = (float)(ty[2] - ty[1]) / (bottom - top);
    cal.by = ty[1] - cal.ay * top;
    cal.valid = true;
    saveCalib();
    Serial.printf("Kalibrierung gespeichert: swap=%d ax=%.5f bx=%.1f ay=%.5f by=%.1f\n",
                  cal.swap, cal.ax, cal.bx, cal.ay, cal.by);
    return;
  }
}
