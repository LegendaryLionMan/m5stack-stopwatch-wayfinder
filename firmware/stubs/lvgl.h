// Stub lvgl.h — ONLY for the offline syntax check of the firmware.
//
// It mirrors the LVGL **9.6** API surface the navigation face uses, which is
// the version `lvgl/lvgl@^9.2.0` resolves to in the base firmware. The
// signatures and the struct layouts below were copied from the real headers
// (lvgl/include/lvgl/widgets/lv_image.h, lvgl/include/lvgl/core/lv_obj.h,
// lvgl/include/lvgl/draw/lv_image_dsc.h), so a mistake here fails the
// offline check exactly as it would fail the real build.
//
// Keep this in step with LVGL: an out-of-date stub is how the JPEG decoder
// ended up calling an API that never existed.
#pragma once
#include <cstdint>
#include <cstddef>

// LVGL 9: `typedef struct _lv_obj_t lv_obj_t;`
typedef struct _lv_obj_t lv_obj_t;
struct lv_font_t;

typedef enum { LV_PART_MAIN = 0 } lv_part_t;
typedef enum { LV_OPA_COVER = 255, LV_OPA_TRANSP = 0 } lv_opa_t;
typedef enum {
    LV_OBJ_FLAG_HIDDEN = 1u << 0,
    LV_OBJ_FLAG_SCROLLABLE = 1u << 4,
    LV_OBJ_FLAG_FLOATING = 1u << 18,
} lv_obj_flag_t;
typedef enum { LV_IMAGE_ALIGN_CENTER = 0 } lv_image_align_t;
typedef enum {
    LV_LABEL_LONG_MODE_WRAP = 0,
    LV_LABEL_LONG_MODE_DOTS = 1,
} lv_label_long_mode_t;
typedef enum {
    LV_COLOR_FORMAT_A8 = 0x0E,
    LV_COLOR_FORMAT_ARGB8888 = 0x10,
    LV_COLOR_FORMAT_RGB565 = 0x12,
} lv_color_format_t;
typedef enum {
    LV_TEXT_ALIGN_AUTO = 0,
    LV_TEXT_ALIGN_LEFT = 1,
    LV_TEXT_ALIGN_CENTER = 2,
    LV_TEXT_ALIGN_RIGHT = 3,
} lv_text_align_t;

/// LVGL 9.6 (lvgl/core/lv_area.h): a point, and the largest plain coordinate.
typedef struct {
    int32_t x;
    int32_t y;
} lv_point_t;
#define LV_COORD_TYPE_SHIFT (29U)
#define LV_COORD_MAX ((1 << LV_COORD_TYPE_SHIFT) - 1)

/// LVGL 9.6 (lvgl/font/lv_text.h): the text-rendering options the face uses.
typedef enum {
    LV_TEXT_FLAG_NONE = 0x00,
    LV_TEXT_FLAG_EXPAND = 0x01,
} lv_text_flag_t;

/// LVGL 9: a radius of this value makes the object fully round.
#define LV_RADIUS_CIRCLE 0x7FFF

/// LVGL 9.6: the magic number identifies a version 9 image header.
#define LV_IMAGE_HEADER_MAGIC 0x19

typedef struct { uint8_t blue : 1; uint8_t green : 2; uint8_t red : 5; } lv_color_t;

/// LVGL 9.6 layout, little endian branch.
typedef struct {
    uint32_t magic : 8;
    uint32_t cf : 8;
    uint32_t flags : 16;
    uint32_t w : 16;
    uint32_t h : 16;
    uint32_t stride : 16;
    uint32_t reserved_2 : 16;
} lv_image_header_t;

/// LVGL 9.6 layout: `data_size` sits on the descriptor, not on the header.
typedef struct {
    lv_image_header_t header;
    uint32_t data_size;
    const uint8_t * data;
    const void * reserved;
    const void * reserved_2;
} lv_image_dsc_t;

extern const lv_font_t lv_font_montserrat_12;
extern const lv_font_t lv_font_montserrat_14;
extern const lv_font_t lv_font_montserrat_16;
extern const lv_font_t lv_font_montserrat_20;
extern const lv_font_t lv_font_montserrat_24;
extern const lv_font_t lv_font_montserrat_28;
extern const lv_font_t lv_font_montserrat_32;
extern const lv_font_t lv_font_montserrat_40;

inline lv_color_t lv_color_hex(uint32_t hex)
{
    lv_color_t c;
    c.blue = hex & 0x1F;
    c.green = (hex >> 5) & 0x3F;
    c.red = (hex >> 11) & 0x1F;
    return c;
}

inline lv_obj_t * lv_screen_active() { return nullptr; }
inline lv_obj_t * lv_obj_create(lv_obj_t * parent) { (void)parent; return nullptr; }
inline void lv_obj_delete(lv_obj_t * o) { (void)o; }
inline void lv_obj_set_size(lv_obj_t *, int32_t, int32_t) {}
inline void lv_obj_set_pos(lv_obj_t *, int32_t, int32_t) {}
inline void lv_obj_set_width(lv_obj_t *, int32_t) {}
inline void lv_obj_set_style_bg_color(lv_obj_t *, lv_color_t, lv_part_t) {}
inline void lv_obj_set_style_bg_opa(lv_obj_t *, lv_opa_t, lv_part_t) {}
inline void lv_obj_set_style_border_width(lv_obj_t *, int32_t, lv_part_t) {}
inline void lv_obj_set_style_pad_all(lv_obj_t *, int32_t, lv_part_t) {}
inline void lv_obj_set_style_text_color(lv_obj_t *, lv_color_t, lv_part_t) {}
inline void lv_obj_set_style_text_font(lv_obj_t *, const lv_font_t *, lv_part_t) {}
inline void lv_obj_set_style_text_align(lv_obj_t *, lv_text_align_t, lv_part_t) {}
inline void lv_obj_set_style_radius(lv_obj_t *, int32_t, lv_part_t) {}
inline void lv_obj_set_style_border_color(lv_obj_t *, lv_color_t, lv_part_t) {}
inline void lv_obj_set_style_border_opa(lv_obj_t *, lv_opa_t, lv_part_t) {}
inline void lv_obj_set_style_image_recolor(lv_obj_t *, lv_color_t, lv_part_t) {}
inline void lv_obj_set_style_image_recolor_opa(lv_obj_t *, lv_opa_t, lv_part_t) {}
inline void lv_obj_set_style_shadow_width(lv_obj_t *, int32_t, lv_part_t) {}
inline void lv_obj_set_style_shadow_offset_y(lv_obj_t *, int32_t, lv_part_t) {}
inline void lv_obj_set_style_shadow_color(lv_obj_t *, lv_color_t, lv_part_t) {}
inline void lv_obj_set_style_shadow_opa(lv_obj_t *, lv_opa_t, lv_part_t) {}
// LVGL 9.6 replaced the generic flag setters with one per flag.
inline void lv_obj_set_hidden(lv_obj_t *, bool) {}
inline void lv_obj_set_scrollable(lv_obj_t *, bool) {}
inline void lv_obj_set_floating(lv_obj_t *, bool) {}
inline void lv_obj_move_foreground(lv_obj_t *) {}
inline void lv_obj_invalidate(lv_obj_t *) {}

inline lv_obj_t * lv_image_create(lv_obj_t * parent) { (void)parent; return nullptr; }
inline void lv_image_set_src(lv_obj_t *, const void *) {}
inline void lv_image_set_scale(lv_obj_t *, uint32_t) {}
inline void lv_image_set_offset_x(lv_obj_t *, int32_t) {}
inline void lv_image_set_offset_y(lv_obj_t *, int32_t) {}
inline void lv_image_set_inner_align(lv_obj_t *, lv_image_align_t) {}

inline lv_obj_t * lv_label_create(lv_obj_t * parent) { (void)parent; return nullptr; }
inline void lv_label_set_text(lv_obj_t *, const char *) {}
/// LVGL returns the label's current text, or "" when it has none. The stub
/// returns a stable empty string so callers that compare before writing
/// (see set_text_if_changed in nav_face.cpp) behave the same as on device.
inline const char * lv_label_get_text(const lv_obj_t *) { return ""; }
inline void lv_label_set_long_mode(lv_obj_t *, lv_label_long_mode_t) {}

/// LVGL 9.6 (lvgl/font/lv_text.h): measure a string. The stub reports a
/// plausible width so the layout maths can be exercised offline; the real
/// library measures with the actual font metrics.
inline void lv_text_get_size(lv_point_t * size_res, const char * text,
                             const lv_font_t *, int32_t, int32_t, int32_t,
                             lv_text_flag_t)
{
    int32_t width = 0;
    for (const char * p = text; p != nullptr && *p != '\0'; ++p) {
        width += 11;
    }
    size_res->x = width;
    size_res->y = 20;
}
