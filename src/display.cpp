#include "display.h"
#include "config.h"
#include "ui.h"
#include <LovyanGFX.hpp>
#include <lvgl.h>

#ifndef XT_TFT_INVERT
#define XT_TFT_INVERT 0
#endif
#ifndef XT_ROTATION
#define XT_ROTATION 1   // 1 = landscape, 3 = landscape flipped
#endif

// ESP32-2432S028R pinout: display on HSPI, touch (XPT2046) on VSPI, backlight on GPIO21
class LGFX : public lgfx::LGFX_Device {
#ifdef XT_PANEL_ST7789
    lgfx::Panel_ST7789 _panel;
#else
    lgfx::Panel_ILI9341 _panel;
#endif
    lgfx::Bus_SPI _bus;
    lgfx::Light_PWM _light;
    lgfx::Touch_XPT2046 _touch;

public:
    LGFX() {
        {
            auto c = _bus.config();
            c.spi_host = HSPI_HOST;
            c.spi_mode = 0;
            c.freq_write = 40000000;
            c.freq_read = 16000000;
            c.use_lock = true;
            c.dma_channel = SPI_DMA_CH_AUTO;
            c.pin_sclk = 14;
            c.pin_mosi = 13;
            c.pin_miso = 12;
            c.pin_dc = 2;
            _bus.config(c);
            _panel.setBus(&_bus);
        }
        {
            auto c = _panel.config();
            c.pin_cs = 15;
            c.pin_rst = -1;
            c.pin_busy = -1;
            c.panel_width = 240;
            c.panel_height = 320;
            c.memory_width = 240;
            c.memory_height = 320;
            c.readable = false;
            c.invert = XT_TFT_INVERT;
            c.rgb_order = false;
            c.dlen_16bit = false;
            c.bus_shared = false;
            _panel.config(c);
        }
        {
            auto c = _light.config();
            c.pin_bl = 21;
            c.invert = false;
            c.freq = 44100;
            c.pwm_channel = 7;
            _light.config(c);
            _panel.setLight(&_light);
        }
        {
            auto c = _touch.config();
            c.x_min = 0; c.x_max = 239;
            c.y_min = 0; c.y_max = 319;
            c.pin_int = 36;
            c.bus_shared = false;
            c.offset_rotation = 0;
            c.spi_host = VSPI_HOST;
            c.freq = 1000000;
            c.pin_sclk = 25;
            c.pin_mosi = 32;
            c.pin_miso = 39;
            c.pin_cs = 33;
            _touch.config(c);
            _panel.setTouch(&_touch);
        }
        setPanel(&_panel);
    }
};

static LGFX tft;
static lv_display_t *disp;
static lv_indev_t *indev;
static const uint32_t BUF_LINES = 20;
static void *drawBuf;

#ifdef XT_DEBUG_SHOT
static bool shotActive = false;
#endif

static void flushCb(lv_display_t *d, const lv_area_t *a, uint8_t *px) {
    uint32_t w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1;
#ifdef XT_DEBUG_SHOT
    if (shotActive) {
        Serial.printf("@FB %d %d %u %u\n", a->x1, a->y1, (unsigned)w, (unsigned)h);
        Serial.write(px, w * h * 2);
    }
#endif
    tft.startWrite();
    tft.setAddrWindow(a->x1, a->y1, w, h);
    tft.writePixels((lgfx::rgb565_t *)px, w * h);
    tft.endWrite();
    lv_display_flush_ready(d);
}

static void touchCb(lv_indev_t *, lv_indev_data_t *data) {
    uint16_t x, y;
    if (tft.getTouch(&x, &y)) {
        data->state = LV_INDEV_STATE_PRESSED;
        data->point.x = x;
        data->point.y = y;
    } else {
        data->state = LV_INDEV_STATE_RELEASED;
    }
}

static void runCalibration() {
    uint16_t cal[8];
    tft.fillScreen(TFT_BLACK);
    tft.setTextColor(TFT_WHITE, TFT_BLACK);
    tft.setFont(&fonts::Font2);
    tft.setTextDatum(textdatum_t::middle_center);
    tft.drawString("Touch the arrows in the corners", tft.width() / 2, tft.height() / 2);
    tft.calibrateTouch(cal, TFT_WHITE, TFT_BLACK, 15);
    cfg::saveTouchCal(cal);
    tft.setTouchCalibrate(cal);
    tft.fillScreen(TFT_BLACK);
}

void display::setBrightness(uint8_t b) { tft.setBrightness(b); }

void display::recalibrate() {
    disableLoopWDT();        // calibration waits for the user's touches
    runCalibration();
    enableLoopWDT();
    lv_obj_invalidate(lv_screen_active());
}

void display::begin(uint8_t brightness) {
    tft.init();
    tft.setRotation(XT_ROTATION);
    tft.setBrightness(brightness);
    tft.fillScreen(TFT_BLACK);

    uint16_t cal[8];
    if (cfg::loadTouchCal(cal)) tft.setTouchCalibrate(cal);
    else runCalibration();

    lv_init();
    lv_tick_set_cb([]() -> uint32_t { return millis(); });

    // One RGB565 buffer: flushCb is synchronous, and the TLS session needs the RAM.
    // (lv_color_t is 3 bytes in LVGL 9, so it must not be used to size the buffer.)
    size_t bytes = tft.width() * BUF_LINES * sizeof(uint16_t);
    drawBuf = heap_caps_malloc(bytes, MALLOC_CAP_DMA);
    disp = lv_display_create(tft.width(), tft.height());
    lv_display_set_flush_cb(disp, flushCb);
    lv_display_set_buffers(disp, drawBuf, nullptr, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);

    indev = lv_indev_create();
    lv_indev_set_type(indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(indev, touchCb);
}

void display::loop() {
#ifdef XT_DEBUG_SHOT
    while (Serial.available()) {
        int ch = Serial.read();
        if (ch >= '0' && ch <= '6') ui::showTab(ch - '0');
        if (ch == 'S') {
            lv_timer_handler();
            shotActive = true;
            lv_obj_invalidate(lv_screen_active());
            lv_timer_handler();
            lv_timer_handler();
            shotActive = false;
            Serial.print("\n@END\n");
        }
    }
#endif
    lv_timer_handler();
}
