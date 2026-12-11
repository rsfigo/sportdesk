#include "display.h"
#include <lvgl.h>
#include <esp_heap_caps.h>
#include "board_pins.h"
#include "touch.h"

static Arduino_DataBus *bus = new Arduino_ESP32QSPI(LCD_CS, LCD_SCK, LCD_D0, LCD_D1, LCD_D2, LCD_D3);
Arduino_GFX *gfx = new Arduino_NV3041A(bus, GFX_NOT_DEFINED /* RST */, 0 /* Rotation */, true /* IPS */);

static const int BUF_LINES = 40;

static void flush_cb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
  gfx->draw16bitRGBBitmap(a->x1, a->y1, (uint16_t *)px, lv_area_get_width(a), lv_area_get_height(a));
  lv_display_flush_ready(d);
}

static void touch_read_cb(lv_indev_t *, lv_indev_data_t *data) {
  int16_t x, y;
  if (touch_read(x, y)) {
    data->point.x = x;
    data->point.y = y;
    data->state = LV_INDEV_STATE_PRESSED;
  } else {
    data->state = LV_INDEV_STATE_RELEASED;
  }
}

bool display_init() {
  ledcAttach(LCD_BL, 5000, 8);
  ledcWrite(LCD_BL, 0);
  bool ok = gfx->begin();
  gfx->fillScreen(0x0000);
  return ok;
}

void display_set_brightness(uint8_t pct) {
  if (pct > 100) pct = 100;
  ledcWrite(LCD_BL, (uint32_t)pct * 255 / 100);
}

void lvgl_init() {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return millis(); });

  lv_display_t *disp = lv_display_create(LCD_W, LCD_H);
  size_t sz = LCD_W * BUF_LINES * 2;
  void *b1 = heap_caps_malloc(sz, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  void *b2 = heap_caps_malloc(sz, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  lv_display_set_buffers(disp, b1, b2, sz, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(disp, flush_cb);

  lv_indev_t *indev = lv_indev_create();
  lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(indev, touch_read_cb);
}
