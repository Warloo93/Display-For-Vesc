// ============================================================================
//  ui.cpp - page management, toast, shared helpers. Hardware-free: the display
//  driver lives in ui_port.cpp so the same pages render in the PC simulator.
// ============================================================================
#include <string.h>
#include "ui_priv.h"

// Page change is instant: a full 320x480 repaint of the ILI9488 over 40 MHz SPI
// (3 bytes / pixel) takes ~95 ms, so a slide would show only a few frames.
#define PAGE_ANIM_MS 0

#define PAGE_STANDBY  UI_PAGE_COUNT             // extra screen after the ride pages
#define PAGE_BMS      2                         // the battery page doubles as standby page 2

static lv_obj_t *page[UI_PAGE_COUNT + 1];
static uint8_t   cur_page = 0;                  // ride page
static bool      sb_on    = false;              // standby active
static uint8_t   sb_sub   = 0;                  // 0 = standby screen, 1 = BMS page

static lv_obj_t *toast = NULL;
static uint32_t  toast_until = 0;

// ============================================================================
//  Helpers
// ============================================================================
int32_t ui_label_y(const lv_font_t *font, int32_t baseline)
{
    // LVGL draws a glyph line with its baseline at  top + line_height - base_line
    return baseline - (font->line_height - font->base_line);
}

lv_obj_t *ui_label(lv_obj_t *parent, int32_t x, int32_t baseline, int32_t w,
                   const lv_font_t *font, lv_color_t col, lv_text_align_t align,
                   int32_t letter_space, const char *txt)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, col, 0);
    lv_obj_set_style_text_align(l, align, 0);
    lv_obj_set_style_text_letter_space(l, letter_space, 0);
    lv_label_set_long_mode(l, LV_LABEL_LONG_MODE_CLIP);       // never wraps
    lv_obj_set_pos(l, x, ui_label_y(font, baseline));
    lv_obj_set_size(l, w, font->line_height);
    lv_label_set_text(l, txt);
    return l;
}

lv_obj_t *ui_rect(lv_obj_t *parent, int32_t x, int32_t y, int32_t w, int32_t h, lv_color_t col)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, col, 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

// LVGL invalidates on every set_text, even with identical text. Skipping
// unchanged strings keeps the SPI traffic down to what actually moved.
void ui_set_text(lv_obj_t *label, const char *txt)
{
    const char *cur = lv_label_get_text(label);
    if (cur && strcmp(cur, txt) == 0) return;
    lv_label_set_text(label, txt);
}

static void anim_y_cb(void *obj, int32_t v) { lv_obj_set_y((lv_obj_t *)obj, v); }

void ui_anim_y(lv_obj_t *obj, int32_t y, uint32_t ms)
{
    lv_anim_delete(obj, anim_y_cb);
    const int32_t from = lv_obj_get_y(obj);
    if (from == y) return;
    if (ms == 0) { lv_obj_set_y(obj, y); return; }
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, obj);
    lv_anim_set_exec_cb(&a, anim_y_cb);
    lv_anim_set_values(&a, from, y);
    lv_anim_set_duration(&a, ms);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
    lv_anim_start(&a);
}

lv_color_t ui_level_color(float f)
{
    return f > 0.45f ? C_GREEN : (f > 0.18f ? C_YELLOW : C_RED);
}

lv_color_t ui_soc_color(float f)
{
    f = f < 0 ? 0 : (f > 1 ? 1 : f);
    // lv_color_mix(a, b, m): m = 255 -> a
    if (f < 0.5f) return lv_color_mix(C_YELLOW, C_RED, (uint8_t)(f * 2.0f * 255.0f));
    return lv_color_mix(C_GREEN, C_YELLOW, (uint8_t)((f - 0.5f) * 2.0f * 255.0f));
}

int32_t ui_text_w(lv_obj_t *l)
{
    lv_point_t p;
    lv_text_get_size(&p, lv_label_get_text(l), lv_obj_get_style_text_font(l, LV_PART_MAIN),
                     lv_obj_get_style_text_letter_space(l, LV_PART_MAIN), 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    return p.x;
}

void ui_center_pair(lv_obj_t *val, lv_obj_t *unit, int32_t gap, int32_t cx)
{
    const int32_t wv = ui_text_w(val), wu = ui_text_w(unit);
    const int32_t x  = cx - (wv + gap + wu) / 2;
    lv_obj_set_x(val, x);
    lv_obj_set_x(unit, x + wv + gap);
}

static lv_obj_t *mkpage(void)
{
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_remove_style_all(s);
    lv_obj_set_style_bg_color(s, C_BG, 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_remove_flag(s, LV_OBJ_FLAG_SCROLLABLE);
    return s;
}

// ============================================================================
//  Public API
// ============================================================================
void ui_init(uint8_t start_page)
{
    ui_port_init();      // lv_init, tick, display, draw buffers

    page[0] = mkpage(); page_main_build(page[0]);
    page[1] = mkpage(); page_stats_build(page[1]);
    page[2] = mkpage(); page_battery_build(page[2]);
    page[PAGE_STANDBY] = mkpage(); page_standby_build(page[PAGE_STANDBY]);

    // Load the saved page before the backlight comes on, so boot never
    // flashes page 1 first.
    ui_set_page(start_page);
    ui_port_backlight_on();
}

void ui_tick(void)
{
    if (toast && (int32_t)(toast_until - lv_tick_get()) <= 0) {
        lv_obj_delete(toast);
        toast = NULL;
    }
    lv_timer_handler();
}

void ui_set_data(const ui_data_t *d)
{
    // All three pages are kept current so a page switch never shows stale
    // values for a frame. Unchanged strings cost nothing (ui_set_text).
    page_main_update(d);
    page_stats_update(d);
    page_battery_update(d);
    page_standby_update(d);
}

void ui_next_page(void)
{
    if (sb_on) {
        sb_sub ^= 1;
        lv_screen_load(page[sb_sub ? PAGE_BMS : PAGE_STANDBY]);
        return;
    }
    cur_page = (uint8_t)((cur_page + 1) % UI_PAGE_COUNT);
    lv_screen_load_anim(page[cur_page], LV_SCREEN_LOAD_ANIM_NONE, PAGE_ANIM_MS, 0, false);
}

void ui_set_page(uint8_t p)
{
    if (p >= UI_PAGE_COUNT) p = 0;
    cur_page = p;
    if (!sb_on) lv_screen_load(page[cur_page]);
}

void ui_set_standby(bool on)
{
    if (on == sb_on) return;
    sb_on  = on;
    sb_sub = 0;                                 // always enter on the battery screen
    lv_screen_load(page[on ? PAGE_STANDBY : cur_page]);
}

bool ui_standby(void) { return sb_on; }

uint8_t ui_current_page(void) { return cur_page; }

void ui_overlay(const char *msg, uint32_t ms)
{
    if (toast) lv_obj_delete(toast);
    toast = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(toast);
    lv_obj_set_size(toast, SCR_W, SCR_H);
    lv_obj_set_style_bg_color(toast, C_BG, 0);
    lv_obj_set_style_bg_opa(toast, LV_OPA_COVER, 0);

    lv_obj_t *l = lv_label_create(toast);
    lv_obj_set_style_text_font(l, &orb_black_28, 0);
    lv_obj_set_style_text_color(l, C_INK, 0);
    lv_obj_set_style_text_letter_space(l, 2, 0);
    lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(l, msg);
    lv_obj_center(l);

    toast_until = lv_tick_get() + ms;
}
