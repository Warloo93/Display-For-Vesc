// ============================================================================
//  ui_page_standby.cpp - standby screen: VESC off (key on, VESC not powered,
//  or charging), BMS connected. Big battery, state of charge, pack voltage;
//  while charging also the charge current and the time to full.
//  A single click toggles between this screen and the BMS (cells) page.
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "ui_priv.h"
#include "assets.h"       // img_bolt (internal linkage: a private copy, ~3 KB flash)

#define DEG "\xC2\xB0" "C"

// ---- battery icon geometry ----
#define BAT_X      95
#define BAT_Y      86
#define BAT_W     131
#define BAT_H     195
#define BAT_BORDER  6
#define FILL_X    (BAT_X + 12)
#define FILL_W    (BAT_W - 24)
#define FILL_BOT  (BAT_Y + BAT_H - 12)          // bottom edge of the fill
#define FILL_MAX  (BAT_H - 24)                  // fill height at 100 %

#define CHARGE_ANIM_MS 1600                     // one "rising" sweep while charging

static lv_obj_t *lblTitle, *fill, *band, *bolt, *lblSoc;
static lv_obj_t *grpIdle, *lblV, *lblVU, *lblT, *lblTU;           // not charging
static lv_obj_t *grpChg, *lblCV, *lblCVU, *lblCA, *lblCAU, *lblFull, *lblFullU;

static int32_t st_fillH  = -1;
static int8_t  st_chg    = -1;
static uint32_t st_col   = 0xFFFFFFFF;

static lv_obj_t *group(lv_obj_t *s)
{
    lv_obj_t *g = lv_obj_create(s);
    lv_obj_remove_style_all(g);
    lv_obj_set_pos(g, 0, 0);
    lv_obj_set_size(g, SCR_W, SCR_H);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_remove_flag(g, LV_OBJ_FLAG_SCROLLABLE);
    return g;
}

static void dot(lv_obj_t *s, int32_t cx, bool active)
{
    lv_obj_t *o = lv_obj_create(s);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, cx - 6, 452);
    lv_obj_set_size(o, 12, 12);
    lv_obj_set_style_radius(o, LV_RADIUS_CIRCLE, 0);
    if (active) {
        lv_obj_set_style_bg_color(o, C_INK, 0);
        lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    } else {
        lv_obj_set_style_border_color(o, C_DIM, 0);
        lv_obj_set_style_border_width(o, 2, 0);
        lv_obj_set_style_border_opa(o, LV_OPA_COVER, 0);
    }
}

void page_standby_build(lv_obj_t *s)
{
    lblTitle = ui_label(s, 0, 37, SCR_W, &orb_black_28, C_DIM, LV_TEXT_ALIGN_CENTER, 4, "VESC OFF");
    ui_rect(s, 0, 52, SCR_W, 2, C_INK);

    // ---- battery ----
    lv_obj_t *term = ui_rect(s, 138, 72, 44, 16, C_INK);
    lv_obj_set_style_radius(term, 5, 0);

    lv_obj_t *body = lv_obj_create(s);
    lv_obj_remove_style_all(body);
    lv_obj_set_pos(body, BAT_X, BAT_Y);
    lv_obj_set_size(body, BAT_W, BAT_H);
    lv_obj_set_style_radius(body, 18, 0);
    lv_obj_set_style_bg_color(body, C_BG, 0);
    lv_obj_set_style_bg_opa(body, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(body, C_INK, 0);
    lv_obj_set_style_border_width(body, BAT_BORDER, 0);
    lv_obj_set_style_border_opa(body, LV_OPA_COVER, 0);

    band = ui_rect(s, FILL_X, FILL_BOT, FILL_W, 0, C_GREEN);           // charge sweep
    lv_obj_set_style_radius(band, 8, 0);
    lv_obj_set_style_bg_opa(band, LV_OPA_40, 0);
    lv_obj_add_flag(band, LV_OBJ_FLAG_HIDDEN);

    fill = ui_rect(s, FILL_X, FILL_BOT, FILL_W, 0, C_GREEN);
    lv_obj_set_style_radius(fill, 8, 0);

    bolt = lv_image_create(s);
    lv_image_set_src(bolt, &img_bolt);
    lv_obj_set_pos(bolt, 160 - 32, 183 - 51);
    lv_obj_set_size(bolt, 64, 102);
    lv_image_set_inner_align(bolt, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_pivot(bolt, img_bolt.header.w / 2, img_bolt.header.h / 2);
    lv_image_set_scale(bolt, 352);                                     // 58 x 94 px
    lv_obj_set_style_image_recolor(bolt, C_INK, 0);
    lv_obj_set_style_image_recolor_opa(bolt, LV_OPA_COVER, 0);
    lv_obj_add_flag(bolt, LV_OBJ_FLAG_HIDDEN);

    lblSoc = ui_label(s, 0, 342, SCR_W, &orb_black_60, C_INK, LV_TEXT_ALIGN_CENTER, 0, "--%");
    ui_rect(s, 0, 358, SCR_W, 2, C_RULE_DIM);

    // ---- not charging: voltage + pack temperature, both centred ----
    grpIdle = group(s);
    lblV  = ui_label(grpIdle, 0, 406, 160, &orb_bold_42, C_INK, LV_TEXT_ALIGN_LEFT, 0, "--.-");
    lblVU = ui_label(grpIdle, 0, 406, 40,  &orb_med_26,  C_DIM, LV_TEXT_ALIGN_LEFT, 0, "V");
    lblT  = ui_label(grpIdle, 0, 437, 80,  &orb_bold_20, C_DIM, LV_TEXT_ALIGN_LEFT, 0, "--");
    lblTU = ui_label(grpIdle, 0, 437, 40,  &orb_med_16,  C_DIM, LV_TEXT_ALIGN_LEFT, 0, DEG);

    // ---- charging: voltage | current, time to full ----
    grpChg = group(s);
    lblCV  = ui_label(grpChg, 20, 396, 110, &orb_bold_30, C_INK,   LV_TEXT_ALIGN_LEFT,  0, "--.-");
    lblCVU = ui_label(grpChg, 0,  396, 30,  &orb_med_20,  C_DIM,   LV_TEXT_ALIGN_LEFT,  0, "V");
    lblCA  = ui_label(grpChg, 150, 396, 128, &orb_bold_27, C_GREEN, LV_TEXT_ALIGN_RIGHT, 0, "--");
    lblCAU = ui_label(grpChg, 282, 396, 18,  &orb_med_16,  C_GREEN, LV_TEXT_ALIGN_RIGHT, 0, "A");
    ui_label(grpChg, 20, 433, 140, &orb_med_14, C_DIM, LV_TEXT_ALIGN_LEFT, 2, "FULL IN");
    lblFull  = ui_label(grpChg, 150, 437, 128, &orb_bold_30, C_INK, LV_TEXT_ALIGN_RIGHT, 0, "--:--");
    lblFullU = ui_label(grpChg, 284, 437, 16,  &orb_med_20,  C_DIM, LV_TEXT_ALIGN_RIGHT, 0, "h");
    lv_obj_add_flag(grpChg, LV_OBJ_FLAG_HIDDEN);

    // page indicator: this screen / BMS page
    dot(s, 148, true);
    dot(s, 172, false);
}

// ---- charge sweep: the band rises from the fill level to the top ----
static void band_cb(void *obj, int32_t h)
{
    lv_obj_set_y((lv_obj_t *)obj, FILL_BOT - h);
    lv_obj_set_height((lv_obj_t *)obj, h);
}

static void band_run(bool on)
{
    lv_anim_delete(band, band_cb);
    if (!on || st_fillH >= FILL_MAX) { lv_obj_add_flag(band, LV_OBJ_FLAG_HIDDEN); return; }
    lv_obj_remove_flag(band, LV_OBJ_FLAG_HIDDEN);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, band);
    lv_anim_set_exec_cb(&a, band_cb);
    lv_anim_set_values(&a, st_fillH, FILL_MAX);
    lv_anim_set_duration(&a, CHARGE_ANIM_MS);
    lv_anim_set_repeat_delay(&a, 300);
    lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

void page_standby_update(const ui_data_t *d)
{
    char buf[24];

    float f = d->soc_pct >= 0 ? d->soc_pct / 100.0f
                              : (d->volts - PACK_EMPTY_V) / (PACK_FULL_V - PACK_EMPTY_V);
    f = fminf(1.0f, fmaxf(0.0f, f));
    const bool chg = d->charging;

    // ---- fill level + colour ----
    const int32_t h = (int32_t)lroundf(f * FILL_MAX);
    const lv_color_t col = ui_soc_color(f);
    const uint32_t col32 = lv_color_to_u32(col);
    bool restart = false;
    if (h != st_fillH) {
        lv_obj_set_y(fill, FILL_BOT - h);
        lv_obj_set_height(fill, h);
        st_fillH = h;
        restart = true;
    }
    if (col32 != st_col) {
        lv_obj_set_style_bg_color(fill, col, 0);
        lv_obj_set_style_bg_color(band, col, 0);
        st_col = col32;
    }
    snprintf(buf, sizeof buf, "%d%%", (int)lroundf(f * 100.0f));
    ui_set_text(lblSoc, buf);

    // ---- mode switch ----
    if ((int8_t)chg != st_chg) {
        ui_set_text(lblTitle, chg ? "CHARGING" : "VESC OFF");
        lv_obj_set_style_text_color(lblTitle, chg ? C_GREEN : C_DIM, 0);
        if (chg) { lv_obj_remove_flag(bolt, LV_OBJ_FLAG_HIDDEN); lv_obj_remove_flag(grpChg, LV_OBJ_FLAG_HIDDEN); lv_obj_add_flag(grpIdle, LV_OBJ_FLAG_HIDDEN); }
        else     { lv_obj_add_flag(bolt, LV_OBJ_FLAG_HIDDEN);    lv_obj_add_flag(grpChg, LV_OBJ_FLAG_HIDDEN);    lv_obj_remove_flag(grpIdle, LV_OBJ_FLAG_HIDDEN); }
        st_chg = chg;
        restart = true;
    }
    if (restart) band_run(chg);

    if (!chg) {
        snprintf(buf, sizeof buf, "%.1f", d->volts);
        ui_set_text(lblV, buf);
        ui_center_pair(lblV, lblVU, 10, SCR_W / 2);
        if (isfinite(d->pack_temp_c)) snprintf(buf, sizeof buf, "%d", (int)lroundf(d->pack_temp_c));
        else                          snprintf(buf, sizeof buf, "--");
        ui_set_text(lblT, buf);
        ui_center_pair(lblT, lblTU, 6, SCR_W / 2);
        return;
    }

    snprintf(buf, sizeof buf, "%.1f", d->volts);
    ui_set_text(lblCV, buf);
    lv_obj_set_x(lblCVU, 20 + ui_text_w(lblCV) + 8);

    // UI current is + discharge; charging current is shown positive with a '+'
    snprintf(buf, sizeof buf, "+%.1f", fabsf(d->current_a));
    ui_set_text(lblCA, buf);

    if (isfinite(d->full_in_min) && d->full_in_min >= 0 && d->full_in_min < 100 * 60) {
        const int m = (int)lroundf(d->full_in_min);
        snprintf(buf, sizeof buf, "%d:%02d", m / 60, m % 60);
    } else {
        snprintf(buf, sizeof buf, "--:--");
    }
    ui_set_text(lblFull, buf);
}
