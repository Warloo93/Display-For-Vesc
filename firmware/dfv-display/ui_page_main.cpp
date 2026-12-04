// ============================================================================
//  ui_page_main.cpp - page 1, the main gauge (HANDOFF section 6)
//  ---------------------------------------------------------------------------
//  Every number is a real 320x480 display pixel. Text is placed by BASELINE
//  (see ui_label) so the ink lands on the targets measured from the user's
//  reference images, not on the CSS demo's centred boxes.
// ============================================================================
#include <stdio.h>
#include <math.h>
#include "ui_priv.h"
#include "assets.h"        // included in exactly one .cpp (internal-linkage images)

// ---- tunables ----
#define BOLT_GROWTH_PCT   20        // OPEN DECISION: bolt growth at full load (0..100)
#define BOLT_POWER_FULL   10000.0f  // W at which the bolt reaches full growth
#define BOLT_BASE_SCALE   128       // asset is drawn at 2x -> 128 = 1:1 on screen
#define STALE_OPA         71        // ~28 % when the link is down
#define NOLIMIT_SPEED_DY  24        // speed + km/h slide while NO LIMIT is up
#define NOLIMIT_POWER_DY  10        // power row slide
#define SLIDE_MS          200
#define BOLT_ANIM_MS      160

// ---- layout (ink targets, HANDOFF 6.2) ----
#define RULE_Y1    53
#define RULE_Y2   194
#define RULE_Y3   414

#define VOLT_X    160
#define VOLT_BL    40      // baseline shared by digits and V
#define VOLT_U_X  266

#define TEMP_L_X   35      // right-anchored boxes: 35..107 and 193..265
#define TEMP_R_X  193
#define TEMP_W     72
#define TEMP_U_L  114
#define TEMP_U_R  272
#define TEMP_BL_TOP   95   // digit ink 73..94 (31 px; matched to reference 02)
#define TEMP_BL_BOT  175   // digit ink 153..174
#define TEMPU_BL_TOP  90   // degC cap centred on the digits
#define TEMPU_BL_BOT 170

#define SPEED_X        65
#define SPEED_W       190
#define SPEED_BL      311  // 118 px: ink 225..310
#define SPEED_BL_WIDE 298  // 84 px, same visual centre, for >= 100 km/h

#define KMH_X     255
#define KMH_W      50
#define KM_BL     263
#define KMH_BAR_Y 276
#define H_BL      309

#define POW_BL    383      // ink 352..382
#define BOLT_X     30
#define BOLT_Y    334
#define BOLT_W     36
#define BOLT_H     58

#define DIST_CAP_BL 437
#define DIST_VAL_BL 471

// ---- widgets ----
static lv_obj_t *batFill, *lblVolt;
static lv_obj_t *lblTemp[4];                 // VESC1, HUB1, VESC2, HUB2
static lv_obj_t *lblSpeed, *lblKm, *kmhBar, *lblH;
static lv_obj_t *imgBolt, *lblSign, *lblPow, *lblPowU;
static lv_obj_t *lblOdo, *lblTrip;
static lv_obj_t *banner;

// ---- remembered state, so styles are only touched on change ----
static int8_t  st_nolimit = -1;   // -1 = unknown
static int8_t  st_wide    = -1;
static int8_t  st_stale   = -1;
static int8_t  st_regen   = -1;
static int32_t st_batW    = -1;
static int32_t st_boltTarget = BOLT_BASE_SCALE;
static int32_t st_boltCur    = BOLT_BASE_SCALE;

static void tick_mark(lv_obj_t *s, int32_t x, bool right)
{
    // left  "|-" : bar at x,   stub x+2..x+11
    // right "-|" : bar at x+9, stub x..x+9
    ui_rect(s, right ? x + 9 : x, 104, 2, 30, C_INK);
    ui_rect(s, right ? x : x + 2, 118, 9, 2, C_INK);
}

void page_main_build(lv_obj_t *s)
{
    // ---- section rules ----
    ui_rect(s, 0, RULE_Y1, SCR_W, 1, C_INK);
    ui_rect(s, 0, RULE_Y2, SCR_W, 1, C_INK);
    ui_rect(s, 0, RULE_Y3, SCR_W, 1, C_INK);

    // ---- battery: outline, nub, fill ----
    lv_obj_t *shell = lv_obj_create(s);
    lv_obj_remove_style_all(shell);
    lv_obj_set_pos(shell, 13, 7);
    lv_obj_set_size(shell, 100, 35);
    lv_obj_set_style_border_color(shell, C_INK, 0);
    lv_obj_set_style_border_width(shell, 2, 0);
    lv_obj_set_style_border_opa(shell, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(shell, 3, 0);

    lv_obj_t *nub = ui_rect(s, 113, 16, 7, 17, C_INK);
    lv_obj_set_style_radius(nub, 2, 0);                  // rounded right end...
    ui_rect(s, 113, 16, 3, 17, C_INK);                    // ...square where it meets the body

    batFill = ui_rect(s, 16, 10, 0, 29, C_GREEN);         // track 94 px
    lv_obj_add_flag(batFill, LV_OBJ_FLAG_HIDDEN);

    // ---- voltage: digits + V share a baseline ----
    lblVolt = ui_label(s, VOLT_X, VOLT_BL, 104, &orb_bold_37, C_INK, LV_TEXT_ALIGN_LEFT, 0, "--.-");
    ui_label(s, VOLT_U_X, VOLT_BL, 32, &orb_bold_26, C_INK, LV_TEXT_ALIGN_LEFT, 0, "V");

    // ---- thermals: RIGHT-anchored, a 3rd digit grows leftward ----
    // index: 0 = VESC1 (top-left)  1 = HUB1 (top-right)
    //        2 = VESC2 (bot-left)  3 = HUB2 (bot-right)
    for (int i = 0; i < 4; i++) {
        const bool right = i & 1, bottom = i & 2;
        lblTemp[i] = ui_label(s, right ? TEMP_R_X : TEMP_L_X, bottom ? TEMP_BL_BOT : TEMP_BL_TOP,
                              TEMP_W, &orb_med_31, C_INK, LV_TEXT_ALIGN_RIGHT, 0, "--");
        ui_label(s, right ? TEMP_U_R : TEMP_U_L, bottom ? TEMPU_BL_BOT : TEMPU_BL_TOP,
                 40, &orb_med_19, C_INK, LV_TEXT_ALIGN_LEFT, 0, "\xC2\xB0" "C");
    }

    // ---- badges: VESC logo + HUB, each between bracket ticks ----
    tick_mark(s, 16, false);
    lv_obj_t *vesc = lv_image_create(s);
    lv_image_set_src(vesc, &img_vesc_logo);
    lv_obj_set_pos(vesc, 33, 111);
    lv_obj_set_style_image_recolor(vesc, C_BLUE, 0);
    lv_obj_set_style_image_recolor_opa(vesc, LV_OPA_COVER, 0);
    tick_mark(s, 133, true);

    tick_mark(s, 176, false);
    ui_label(s, 160, 130, 160, &orb_black_28, C_YELLOW, LV_TEXT_ALIGN_CENTER, 1, "HUB");
    tick_mark(s, 292, true);

    // ---- speed: LEFT-anchored on the first digit ----
    lblSpeed = ui_label(s, SPEED_X, SPEED_BL, SPEED_W, &orb_black_118, C_INK,
                        LV_TEXT_ALIGN_LEFT, -5, "0");

    lblKm  = ui_label(s, KMH_X, KM_BL, KMH_W, &orb_bold_26, C_INK, LV_TEXT_ALIGN_CENTER, 0, "km");
    kmhBar = ui_rect (s, KMH_X + 4, KMH_BAR_Y, 42, 2, C_INK);
    lblH   = ui_label(s, KMH_X, H_BL, KMH_W, &orb_bold_26, C_INK, LV_TEXT_ALIGN_CENTER, 0, "h");

    // ---- power: bolt | sign slot | digits | W - four fixed anchors ----
    imgBolt = lv_image_create(s);
    lv_image_set_src(imgBolt, &img_bolt);
    lv_obj_set_pos(imgBolt, BOLT_X, BOLT_Y);
    lv_obj_set_size(imgBolt, BOLT_W, BOLT_H);          // fixed box...
    lv_image_set_inner_align(imgBolt, LV_IMAGE_ALIGN_CENTER);
    lv_image_set_pivot(imgBolt, img_bolt.header.w / 2, img_bolt.header.h / 2);
    lv_image_set_scale(imgBolt, BOLT_BASE_SCALE);       // ...art scales about its centre
    lv_obj_set_style_image_recolor(imgBolt, C_AMBER, 0);
    lv_obj_set_style_image_recolor_opa(imgBolt, LV_OPA_COVER, 0);

    lblSign = ui_label(s,  68, POW_BL,  26, &orb_bold_42, C_INK, LV_TEXT_ALIGN_RIGHT, 0, "");
    lblPow  = ui_label(s,  96, POW_BL, 157, &orb_bold_42, C_INK, LV_TEXT_ALIGN_LEFT, -1, "0");
    lblPowU = ui_label(s, 259, POW_BL,  52, &orb_bold_42, C_INK, LV_TEXT_ALIGN_LEFT,  0, "W");

    // ---- distance ----
    lv_obj_t *c;
    c = ui_label(s,   7, DIST_CAP_BL, 120, &orb_medi_22, C_INK, LV_TEXT_ALIGN_LEFT, 0, "Odo");
    lv_obj_set_style_text_opa(c, 230, 0);
    c = ui_label(s, 260, DIST_CAP_BL,  60, &orb_medi_22, C_INK, LV_TEXT_ALIGN_LEFT, 0, "Trip");
    lv_obj_set_style_text_opa(c, 230, 0);
    lblOdo  = ui_label(s,  20, DIST_VAL_BL, 150, &orb_boldi_27, C_INK, LV_TEXT_ALIGN_LEFT, 0, "0.0");
    lblTrip = ui_label(s, 214, DIST_VAL_BL, 104, &orb_boldi_27, C_INK, LV_TEXT_ALIGN_LEFT, 0, "0.0");

    // ---- NO LIMIT banner: y 195..237, under the y 194 rule; pushes content down ----
    banner = ui_rect(s, 0, 195, SCR_W, 42, C_RED);
    lv_obj_t *bt = lv_label_create(banner);
    lv_obj_set_style_text_font(bt, &orb_black_28, 0);
    lv_obj_set_style_text_color(bt, C_BG, 0);
    lv_obj_set_style_text_letter_space(bt, 2, 0);
    lv_label_set_text(bt, "NO LIMIT");
    lv_obj_center(bt);
    lv_obj_add_flag(banner, LV_OBJ_FLAG_HIDDEN);
}

// ---- bolt scale animation ----
static void bolt_scale_cb(void *obj, int32_t v)
{
    st_boltCur = v;
    lv_image_set_scale((lv_obj_t *)obj, (uint32_t)v);
}

static void bolt_to(int32_t target)
{
    if (target == st_boltTarget) return;
    st_boltTarget = target;
    lv_anim_delete(imgBolt, bolt_scale_cb);
    lv_anim_t a;
    lv_anim_init(&a);
    lv_anim_set_var(&a, imgBolt);
    lv_anim_set_exec_cb(&a, bolt_scale_cb);
    lv_anim_set_values(&a, st_boltCur, target);
    lv_anim_set_duration(&a, BOLT_ANIM_MS);
    lv_anim_set_path_cb(&a, lv_anim_path_ease_out);
    lv_anim_start(&a);
}

// Speed / km/h / power-row y for the current banner + font state.
static void place_rows(bool nolimit, bool wide, uint32_t ms)
{
    const lv_font_t *f = wide ? &orb_black_84 : &orb_black_118;
    const int32_t dS = nolimit ? NOLIMIT_SPEED_DY : 0;
    const int32_t dP = nolimit ? NOLIMIT_POWER_DY : 0;

    ui_anim_y(lblSpeed, ui_label_y(f, wide ? SPEED_BL_WIDE : SPEED_BL) + dS, ms);
    ui_anim_y(lblKm,    ui_label_y(&orb_bold_26, KM_BL) + dS, ms);
    ui_anim_y(kmhBar,   KMH_BAR_Y + dS, ms);
    ui_anim_y(lblH,     ui_label_y(&orb_bold_26, H_BL) + dS, ms);

    ui_anim_y(imgBolt,  BOLT_Y + dP, ms);
    ui_anim_y(lblSign,  ui_label_y(&orb_bold_42, POW_BL) + dP, ms);
    ui_anim_y(lblPow,   ui_label_y(&orb_bold_42, POW_BL) + dP, ms);
    ui_anim_y(lblPowU,  ui_label_y(&orb_bold_42, POW_BL) + dP, ms);
}

void page_main_update(const ui_data_t *d)
{
    char buf[24];

    const bool  live = d->link_up;
    const int   spd  = live ? (int)lroundf(fmaxf(d->speed_kmh, 0.0f)) : 0;
    const float pwf  = live ? d->power_w : 0.0f;
    const int   pw   = (int)lroundf(pwf);

    // ---- banner + font mode -> row positions ----
    const bool nolimit = !d->limit_active;
    const bool wide    = spd >= 100;
    if (nolimit != st_nolimit || wide != st_wide) {
        if (wide != st_wide) {
            lv_obj_set_style_text_font(lblSpeed, wide ? &orb_black_84 : &orb_black_118, 0);
            lv_obj_set_style_text_letter_space(lblSpeed, wide ? -4 : -5, 0);
            lv_obj_set_height(lblSpeed, (wide ? &orb_black_84 : &orb_black_118)->line_height);
        }
        // Only a banner change slides (and not on the first frame); a font swap jumps.
        const uint32_t ms = (nolimit != st_nolimit && st_nolimit != -1) ? SLIDE_MS : 0;
        place_rows(nolimit, wide, ms);
        if (nolimit) lv_obj_remove_flag(banner, LV_OBJ_FLAG_HIDDEN);
        else         lv_obj_add_flag(banner, LV_OBJ_FLAG_HIDDEN);
        st_nolimit = nolimit;
        st_wide    = wide;
    }

    // ---- speed ----
    snprintf(buf, sizeof buf, "%d", spd);
    ui_set_text(lblSpeed, buf);

    // ---- power: sign in its own slot (true minus U+2212) ----
    ui_set_text(lblSign, pw < 0 ? "\xE2\x88\x92" : "");
    snprintf(buf, sizeof buf, "%d", pw < 0 ? -pw : pw);
    ui_set_text(lblPow, buf);

    // ---- bolt: grows with |power|, amber drive / green regen ----
    const float load = fminf(1.0f, fabsf(pwf) / BOLT_POWER_FULL);
    bolt_to(BOLT_BASE_SCALE + (int32_t)lroundf(BOLT_BASE_SCALE * (BOLT_GROWTH_PCT / 100.0f) * load));
    const bool regen = pw < 0;
    if (regen != st_regen) {
        lv_obj_set_style_image_recolor(imgBolt, regen ? C_GREEN : C_AMBER, 0);
        st_regen = regen;
    }

    // ---- link-lost dimming ----
    if ((int8_t)!live != st_stale) {
        const lv_opa_t o = live ? LV_OPA_COVER : STALE_OPA;
        lv_obj_set_style_text_opa(lblSpeed, o, 0);
        lv_obj_set_style_text_opa(lblSign,  o, 0);
        lv_obj_set_style_text_opa(lblPow,   o, 0);
        lv_obj_set_style_text_opa(lblPowU,  o, 0);
        lv_obj_set_style_image_opa(imgBolt, o, 0);
        st_stale = !live;
    }

    // ---- pack: fill + voltage (keeps last value when the link drops) ----
    if (d->have_telemetry) {
        float f = d->soc_pct >= 0 ? d->soc_pct / 100.0f
                                  : (d->volts - PACK_EMPTY_V) / (PACK_FULL_V - PACK_EMPTY_V);
        f = fminf(1.0f, fmaxf(0.0f, f));
        const int32_t w = (int32_t)lroundf(f * 94.0f);
        if (w != st_batW) {
            if (w > 0) {
                lv_obj_set_width(batFill, w);
                lv_obj_set_style_bg_color(batFill, ui_level_color(f), 0);
                lv_obj_remove_flag(batFill, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(batFill, LV_OBJ_FLAG_HIDDEN);
            }
            st_batW = w;
        }
        snprintf(buf, sizeof buf, "%.1f", d->volts);
        ui_set_text(lblVolt, buf);

        const float t[4] = { d->temp_vesc1, d->temp_hub1, d->temp_vesc2, d->temp_hub2 };
        for (int i = 0; i < 4; i++) {
            snprintf(buf, sizeof buf, "%d", (int)lroundf(t[i]));
            ui_set_text(lblTemp[i], buf);
        }
    }

    // ---- distance ----
    snprintf(buf, sizeof buf, "%.1f", d->odo_km);
    ui_set_text(lblOdo, buf);
    snprintf(buf, sizeof buf, "%.1f", d->trip_km);
    ui_set_text(lblTrip, buf);
}
