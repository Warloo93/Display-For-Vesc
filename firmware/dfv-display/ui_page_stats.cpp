// ============================================================================
//  ui_page_stats.cpp - page 2, ride stats (HANDOFF section 7)
//  Values left-anchored at x 14 (pairs at 14 / 170); units share the value's
//  baseline on their own anchor.
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "ui_priv.h"

#define CAP_LS   2      // 0.14 em caption letter-spacing
#define DEG      "\xC2\xB0" "C"

static lv_obj_t *lblRide, *lblTop, *lblPeakP;
static lv_obj_t *lblPair[4];     // VESC1, VESC2, HUB1, HUB2

void ui_page_header(lv_obj_t *s, const char *title, int32_t rule_y)
{
    ui_label(s, 0, 34, SCR_W, &orb_bold_18, C_INK, LV_TEXT_ALIGN_CENTER, 5, title);
    ui_rect(s, 0, rule_y, SCR_W, 1, C_INK);
}

// caption at `y` (box top in the demo), value baseline y+52
static lv_obj_t *single_row(lv_obj_t *s, int32_t y, const char *cap, const char *unit)
{
    ui_label(s, 14, y + 13, 292, &orb_med_14, C_DIM, LV_TEXT_ALIGN_LEFT, CAP_LS, cap);
    lv_obj_t *v = ui_label(s, 14, y + 52, 200, &orb_bold_37, C_INK, LV_TEXT_ALIGN_LEFT, -1, "0");
    if (unit) ui_label(s, 218, y + 52, 88, &orb_med_20, C_DIM, LV_TEXT_ALIGN_LEFT, 0, unit);
    return v;
}

static void pair_row(lv_obj_t *s, int32_t y, const char *cap, const char *a, const char *b,
                     lv_obj_t **va, lv_obj_t **vb)
{
    ui_label(s, 14, y + 13, 292, &orb_med_14, C_DIM, LV_TEXT_ALIGN_LEFT, CAP_LS, cap);
    ui_label(s,  14, y + 31, 130, &orb_med_12, C_DIM, LV_TEXT_ALIGN_LEFT, CAP_LS, a);
    ui_label(s, 170, y + 31, 130, &orb_med_12, C_DIM, LV_TEXT_ALIGN_LEFT, CAP_LS, b);
    *va = ui_label(s,  14, y + 64, 82, &orb_bold_30, C_INK, LV_TEXT_ALIGN_LEFT, -1, "0");
    *vb = ui_label(s, 170, y + 64, 82, &orb_bold_30, C_INK, LV_TEXT_ALIGN_LEFT, -1, "0");
    ui_label(s,  98, y + 64, 40, &orb_med_16, C_DIM, LV_TEXT_ALIGN_LEFT, 0, DEG);
    ui_label(s, 254, y + 64, 40, &orb_med_16, C_DIM, LV_TEXT_ALIGN_LEFT, 0, DEG);
}

void page_stats_build(lv_obj_t *s)
{
    ui_page_header(s, "RIDE STATS", 53);

    lblRide  = single_row(s,  58, "RIDE TIME",  NULL);
    ui_rect(s, 0, 126, SCR_W, 1, C_RULE_DIM);
    lblTop   = single_row(s, 138, "TOP SPEED",  "km/h");
    ui_rect(s, 0, 206, SCR_W, 1, C_RULE_DIM);
    lblPeakP = single_row(s, 218, "PEAK POWER", "W");
    ui_rect(s, 0, 286, SCR_W, 1, C_RULE_DIM);
    pair_row(s, 298, "PEAK CONTROLLER", "VESC 1", "VESC 2", &lblPair[0], &lblPair[1]);
    ui_rect(s, 0, 380, SCR_W, 1, C_RULE_DIM);
    pair_row(s, 392, "PEAK HUB", "HUB 1", "HUB 2", &lblPair[2], &lblPair[3]);
}

void page_stats_update(const ui_data_t *d)
{
    char buf[24];
    const uint32_t t = d->ride_s;
    snprintf(buf, sizeof buf, "%lu:%02lu:%02lu",
             (unsigned long)(t / 3600), (unsigned long)(t / 60 % 60), (unsigned long)(t % 60));
    ui_set_text(lblRide, buf);

    snprintf(buf, sizeof buf, "%d", (int)lroundf(d->peak_speed_kmh));
    ui_set_text(lblTop, buf);
    snprintf(buf, sizeof buf, "%d", (int)lroundf(d->peak_power_w));
    ui_set_text(lblPeakP, buf);

    const float p[4] = { d->peak_vesc1, d->peak_vesc2, d->peak_hub1, d->peak_hub2 };
    for (int i = 0; i < 4; i++) {
        snprintf(buf, sizeof buf, "%d", (int)lroundf(p[i]));
        ui_set_text(lblPair[i], buf);
    }
}
