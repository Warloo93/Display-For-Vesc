/*******************************************************************************
 * Size: 10 px
 * Bpp: 4
 * Opts: --font /tmp/tmp.Qpso7F2aDt/Orbitron-500.ttf --size 10 -r 0x30-0x39 --bpp 4 --format lvgl --no-compress --no-prefilter --force-fast-kern-format -o /home/claude/dfv-display/tools/../src/fonts/orb_med_10.c --lv-font-name orb_med_10
 ******************************************************************************/

#ifdef LV_LVGL_H_INCLUDE_SIMPLE
#include "lvgl.h"
#else
#include "lvgl.h"
#endif

#ifndef ORB_MED_10
#define ORB_MED_10 1
#endif

#if ORB_MED_10

/*-----------------
 *    BITMAPS
 *----------------*/

/*Store the image of the glyphs*/
static LV_ATTRIBUTE_LARGE_CONST const uint8_t glyph_bitmap[] = {
    /* U+0030 "0" */
    0x2e, 0xff, 0xff, 0xf6, 0x6b, 0x22, 0x26, 0xfc,
    0x7a, 0x0, 0x7e, 0xac, 0x7a, 0xa, 0xd2, 0x5c,
    0x7c, 0xda, 0x0, 0x5c, 0x6f, 0xa2, 0x22, 0x6c,
    0x2e, 0xff, 0xff, 0xf6,

    /* U+0031 "1" */
    0x6, 0xf5, 0x4f, 0xe5, 0x43, 0xb5, 0x0, 0xb5,
    0x0, 0xb5, 0x0, 0xb5, 0x0, 0xb5,

    /* U+0032 "2" */
    0x2e, 0xff, 0xff, 0xf6, 0x59, 0x22, 0x22, 0x6c,
    0x0, 0x0, 0x0, 0x5c, 0x2e, 0xff, 0xff, 0xf8,
    0x6b, 0x22, 0x22, 0x20, 0x7b, 0x22, 0x22, 0x21,
    0x7f, 0xff, 0xff, 0xfc,

    /* U+0033 "3" */
    0x2e, 0xff, 0xff, 0xe2, 0x58, 0x22, 0x22, 0xb6,
    0x0, 0x0, 0x0, 0xa7, 0x2, 0xff, 0xff, 0xf7,
    0x0, 0x22, 0x22, 0x7b, 0x47, 0x22, 0x22, 0x7b,
    0x2e, 0xff, 0xff, 0xf6,

    /* U+0034 "4" */
    0x0, 0x0, 0xbe, 0x0, 0x2, 0xdd, 0xe0, 0x3,
    0xe8, 0x3e, 0x5, 0xe5, 0x3, 0xe0, 0xff, 0xff,
    0xff, 0xe2, 0x22, 0x25, 0xe2, 0x0, 0x0, 0x3e,
    0x0,

    /* U+0035 "5" */
    0x7f, 0xff, 0xff, 0xfc, 0x7b, 0x22, 0x22, 0x21,
    0x7a, 0x0, 0x0, 0x0, 0x7f, 0xff, 0xff, 0xe6,
    0x12, 0x22, 0x22, 0x6c, 0x58, 0x22, 0x22, 0x6c,
    0x2e, 0xff, 0xff, 0xf6,

    /* U+0036 "6" */
    0x2e, 0xff, 0xff, 0x90, 0x6b, 0x22, 0x22, 0x10,
    0x7a, 0x0, 0x0, 0x0, 0x7f, 0xff, 0xff, 0xf6,
    0x7b, 0x22, 0x22, 0x6c, 0x6b, 0x22, 0x22, 0x6c,
    0x2e, 0xff, 0xff, 0xf6,

    /* U+0037 "7" */
    0xff, 0xff, 0xfa, 0x2, 0x22, 0x23, 0xf0, 0x0,
    0x0, 0xf, 0x0, 0x0, 0x0, 0xf0, 0x0, 0x0,
    0xf, 0x0, 0x0, 0x0, 0xf0, 0x0, 0x0, 0xf,
    0x0,

    /* U+0038 "8" */
    0x2e, 0xff, 0xff, 0xf6, 0x6b, 0x22, 0x22, 0x6c,
    0x6a, 0x0, 0x0, 0x5c, 0x4f, 0xff, 0xff, 0xfa,
    0x7a, 0x0, 0x0, 0x5c, 0x6b, 0x22, 0x22, 0x6c,
    0x2e, 0xff, 0xff, 0xf6,

    /* U+0039 "9" */
    0x3e, 0xff, 0xff, 0xf6, 0x7a, 0x22, 0x22, 0x7b,
    0x79, 0x0, 0x0, 0x5b, 0x4f, 0xff, 0xff, 0xfb,
    0x1, 0x22, 0x22, 0x7b, 0x2, 0x22, 0x22, 0x7b,
    0x2e, 0xff, 0xff, 0xf6
};


/*---------------------
 *  GLYPH DESCRIPTION
 *--------------------*/

static const lv_font_fmt_txt_glyph_dsc_t glyph_dsc[] = {
    {.bitmap_index = 0, .adv_w = 0, .box_w = 0, .box_h = 0, .ofs_x = 0, .ofs_y = 0} /* id = 0 reserved */,
    {.bitmap_index = 0, .adv_w = 133, .box_w = 8, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 28, .adv_w = 63, .box_w = 4, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 42, .adv_w = 133, .box_w = 8, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 70, .adv_w = 132, .box_w = 8, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 98, .adv_w = 117, .box_w = 7, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 123, .adv_w = 133, .box_w = 8, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 151, .adv_w = 131, .box_w = 8, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 179, .adv_w = 106, .box_w = 7, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 204, .adv_w = 133, .box_w = 8, .box_h = 7, .ofs_x = 0, .ofs_y = 0},
    {.bitmap_index = 232, .adv_w = 132, .box_w = 8, .box_h = 7, .ofs_x = 0, .ofs_y = 0}
};

/*---------------------
 *  CHARACTER MAPPING
 *--------------------*/



/*Collect the unicode lists and glyph_id offsets*/
static const lv_font_fmt_txt_cmap_t cmaps[] =
{
    {
        .range_start = 48, .range_length = 10, .glyph_id_start = 1,
        .unicode_list = NULL, .glyph_id_ofs_list = NULL, .list_length = 0, .type = LV_FONT_FMT_TXT_CMAP_FORMAT0_TINY
    }
};



/*--------------------
 *  ALL CUSTOM DATA
 *--------------------*/

#if LVGL_VERSION_MAJOR == 8
/*Store all the custom data of the font*/
static  lv_font_fmt_txt_glyph_cache_t cache;
#endif

#if LVGL_VERSION_MAJOR >= 8
static const lv_font_fmt_txt_dsc_t font_dsc = {
#else
static lv_font_fmt_txt_dsc_t font_dsc = {
#endif
    .glyph_bitmap = glyph_bitmap,
    .glyph_dsc = glyph_dsc,
    .cmaps = cmaps,
    .kern_dsc = NULL,
    .kern_scale = 0,
    .cmap_num = 1,
    .bpp = 4,
    .kern_classes = 0,
    .bitmap_format = 0,
#if LVGL_VERSION_MAJOR == 8
    .cache = &cache
#endif
};



/*-----------------
 *  PUBLIC FONT
 *----------------*/

/*Initialize a public general font descriptor*/
#if LVGL_VERSION_MAJOR >= 8
const lv_font_t orb_med_10 = {
#else
lv_font_t orb_med_10 = {
#endif
    .get_glyph_dsc = lv_font_get_glyph_dsc_fmt_txt,    /*Function pointer to get glyph's data*/
    .get_glyph_bitmap = lv_font_get_bitmap_fmt_txt,    /*Function pointer to get glyph's bitmap*/
    .line_height = 7,          /*The maximum line height required by the font*/
    .base_line = 0,             /*Baseline measured from the bottom of the line*/
#if !(LVGL_VERSION_MAJOR == 6 && LVGL_VERSION_MINOR == 0)
    .subpx = LV_FONT_SUBPX_NONE,
#endif
#if LV_VERSION_CHECK(7, 4, 0) || LVGL_VERSION_MAJOR >= 8
    .underline_position = -1,
    .underline_thickness = 1,
#endif
    .dsc = &font_dsc,          /*The custom font data. Will be accessed by `get_glyph_bitmap/dsc` */
#if LV_VERSION_CHECK(8, 2, 0) || LVGL_VERSION_MAJOR >= 9
    .fallback = NULL,
#endif
    .user_data = NULL,
};



#endif /*#if ORB_MED_10*/

