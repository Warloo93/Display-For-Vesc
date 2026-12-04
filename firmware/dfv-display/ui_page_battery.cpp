// ============================================================================
//  ui_page_battery.cpp - page 3, battery (HANDOFF section 8)
//  Pack voltage / SoC / current come from the VESC telemetry. Pack temperature
//  and the 21 bank voltages need a BMS packet; until one arrives they show
//  "--" (never fake numbers).
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "ui_priv.h"

#define CAP_LS 2
#define DEG    "\xC2\xB0" "C"

static const int16_t COL_X[3] = { 10, 112, 214 };
static const int16_t ROW_Y[7] = { 192, 232, 272, 312, 352, 392, 432 };   // last ends at 472

typedef struct {
    lv_obj_t *box, *val, *bar;
    int8_t    mark;        // 0 none, -1 lowest (red), +1 highest (blue)
    int32_t   barW;
} cell_t;

static lv_obj_t *lblVolt, *lblSoc, *lblCur, *lblTemp, *lblDelta;
static cell_t    cell[UI_CELL_COUNT];

void page_battery_build(lv_obj_t *s)
{
    ui_page_header(s, "BATTERY", 40);

    lblVolt = ui_label(s,  14, 94, 134, &orb_black_46, C_INK, LV_TEXT_ALIGN_LEFT, -1, "--.-");
    ui_label(s, 150, 94, 30, &orb_med_26, C_DIM, LV_TEXT_ALIGN_LEFT, 0, "V");
    lblSoc  = ui_label(s, 232, 89, 78, &orb_bold_30, C_INK, LV_TEXT_ALIGN_RIGHT, 0, "--%");

    ui_label(s,  14, 121, 150, &orb_med_12, C_DIM, LV_TEXT_ALIGN_LEFT, CAP_LS, "CURRENT");
    ui_label(s, 186, 121, 120, &orb_med_12, C_DIM, LV_TEXT_ALIGN_LEFT, CAP_LS, "AVG TEMP");
    lblCur  = ui_label(s,  14, 152, 98, &orb_bold_27, C_INK, LV_TEXT_ALIGN_LEFT, 0, "--");
    ui_label(s, 114, 152, 30, &orb_med_16, C_DIM, LV_TEXT_ALIGN_LEFT, 0, "A");
    lblTemp = ui_label(s, 186, 152, 68, &orb_bold_27, C_INK, LV_TEXT_ALIGN_LEFT, 0, "--");
    ui_label(s, 256, 152, 40, &orb_med_16, C_DIM, LV_TEXT_ALIGN_LEFT, 0, DEG);

    ui_rect(s, 0, 166, SCR_W, 1, C_RULE_DIM);
    ui_label(s, 10, 187, 160, &orb_med_12, C_DIM, LV_TEXT_ALIGN_LEFT, CAP_LS, "21 BANKS");
    lblDelta = ui_label(s, 170, 187, 140, &orb_med_12, C_DIM, LV_TEXT_ALIGN_RIGHT, 1,
                        "\xCE\x94 -- mV");

    // ---- 3 x 7 bank grid, bank 1 top-left, filled row by row ----
    char idx[4];
    for (int i = 0; i < UI_CELL_COUNT; i++) {
        const int32_t x = COL_X[i % 3], y = ROW_Y[i / 3];
        cell_t *c = &cell[i];

        c->box = lv_obj_create(s);
        lv_obj_remove_style_all(c->box);
        lv_obj_set_pos(c->box, x, y);
        lv_obj_set_size(c->box, 94, 40);
        lv_obj_set_style_bg_color(c->box, C_CELL_BG, 0);
        lv_obj_set_style_bg_opa(c->box, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(c->box, C_CELL_BRD, 0);
        lv_obj_set_style_border_width(c->box, 1, 0);
        lv_obj_set_style_border_opa(c->box, LV_OPA_COVER, 0);
        lv_obj_set_style_radius(c->box, 2, 0);

        // children live on the page, not in the box: no padding/border maths
        snprintf(idx, sizeof idx, "%02d", i + 1);
        ui_label(s, x + 6, y + 14, 30, &orb_med_10, C_DIM, LV_TEXT_ALIGN_LEFT, 1, idx);
        c->val = ui_label(s, x + 6, y + 33, 84, &orb_bold_20, C_INK, LV_TEXT_ALIGN_LEFT, 0, "-.--");
        c->bar = ui_rect(s, x + 1, y + 36, 0, 3, C_GREEN);
        lv_obj_add_flag(c->bar, LV_OBJ_FLAG_HIDDEN);
        c->mark = 0;
        c->barW = 0;
    }
}

static void cell_mark(cell_t *c, int8_t m)
{
    if (m == c->mark) return;
    const lv_color_t col = m < 0 ? C_RED : (m > 0 ? C_BLUE : C_CELL_BRD);
    lv_obj_set_style_border_color(c->box, col, 0);
    lv_obj_set_style_text_color(c->val, m ? col : C_INK, 0);
    c->mark = m;
}

static void cell_bar(cell_t *c, float frac)
{
    const int32_t w = (int32_t)lroundf(frac * 92.0f);   // inner width of the 94 px box
    if (w == c->barW) return;
    if (w > 0) {
        lv_obj_set_width(c->bar, w);
        lv_obj_set_style_bg_color(c->bar, ui_level_color(frac), 0);
        lv_obj_remove_flag(c->bar, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(c->bar, LV_OBJ_FLAG_HIDDEN);
    }
    c->barW = w;
}

void page_battery_update(const ui_data_t *d)
{
    char buf[24];

    // ---- pack (BMS when connected, else VESC telemetry) ----
    if (d->have_telemetry || d->bms_valid) {
        float f = d->soc_pct >= 0 ? d->soc_pct / 100.0f      // BMS coulomb counter when available
                                  : (d->volts - PACK_EMPTY_V) / (PACK_FULL_V - PACK_EMPTY_V);
        f = fminf(1.0f, fmaxf(0.0f, f));
        snprintf(buf, sizeof buf, "%.1f", d->volts);
        ui_set_text(lblVolt, buf);
        snprintf(buf, sizeof buf, "%d%%", (int)lroundf(f * 100.0f));
        ui_set_text(lblSoc, buf);
        const float a = (d->link_up || d->bms_valid) ? d->current_a : 0.0f;
        // true minus for regen current
        snprintf(buf, sizeof buf, "%s%.1f", a < -0.05f ? "\xE2\x88\x92" : "", fabsf(a));
        ui_set_text(lblCur, buf);
    }

    // ---- BMS ----
    if (!d->bms_valid || d->cell_count == 0) {
        ui_set_text(lblTemp, "--");
        ui_set_text(lblDelta, "\xCE\x94 -- mV");
        for (int i = 0; i < UI_CELL_COUNT; i++) {
            ui_set_text(cell[i].val, "-.--");
            cell_bar(&cell[i], 0.0f);
            cell_mark(&cell[i], 0);
        }
        return;
    }

    if (isfinite(d->pack_temp_c)) snprintf(buf, sizeof buf, "%d", (int)lroundf(d->pack_temp_c));
    else                          snprintf(buf, sizeof buf, "--");
    ui_set_text(lblTemp, buf);

    const int n = d->cell_count < UI_CELL_COUNT ? d->cell_count : UI_CELL_COUNT;
    int lo = 0, hi = 0;
    for (int i = 1; i < n; i++) {
        if (d->cell_mv[i] < d->cell_mv[lo]) lo = i;
        if (d->cell_mv[i] > d->cell_mv[hi]) hi = i;
    }
    const int spread = d->cell_mv[hi] - d->cell_mv[lo];
    snprintf(buf, sizeof buf, "\xCE\x94 %d mV", spread);
    ui_set_text(lblDelta, buf);

    for (int i = 0; i < UI_CELL_COUNT; i++) {
        cell_t *c = &cell[i];
        if (i >= n) {
            ui_set_text(c->val, "-.--");
            cell_bar(c, 0.0f);
            cell_mark(c, 0);
            continue;
        }
        const float v = d->cell_mv[i] / 1000.0f;
        snprintf(buf, sizeof buf, "%.2f", v);
        ui_set_text(c->val, buf);
        cell_bar(c, fminf(1.0f, fmaxf(0.0f, (v - 3.0f) / 1.2f)));
        cell_mark(c, spread > 0 ? (i == lo ? -1 : (i == hi ? 1 : 0)) : 0);
    }
}
