#include "spice_ui.h"

static lv_style_t style_win_bg;
static lv_style_t style_titlebar;
static lv_style_t style_bevel_out;
static lv_style_t style_bevel_in;
static lv_style_t style_btn;
static lv_style_t style_btn_pressed;

#define SPICEOS_GRAY_BG    lv_color_hex(0xAAAAAA)
#define SPICEOS_GRAY_LIGHT lv_color_hex(0xDCDCDC)
#define SPICEOS_GRAY_DARK  lv_color_hex(0x555555)
#define SPICEOS_BLUE_TITLE lv_color_hex(0x4A6B82)
#define SPICEOS_TEXT_BLACK lv_color_hex(0x000000)
#define SPICEOS_TEXT_WHITE lv_color_hex(0xFFFFFF)

void spiceos_style_bevel(lv_obj_t *object, bool recessed)
{
    lv_obj_set_style_bg_color(object, recessed ? lv_color_hex(0x959595) : SPICEOS_GRAY_BG, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_border_color(object, recessed ? SPICEOS_GRAY_DARK : SPICEOS_GRAY_LIGHT, 0);
    lv_obj_set_style_outline_color(object, recessed ? SPICEOS_GRAY_LIGHT : SPICEOS_GRAY_DARK, 0);
    lv_obj_set_style_outline_width(object, 1, 0);
    lv_obj_set_style_radius(object, 0, 0);
}

void spiceos_style_title(lv_obj_t *object)
{
    lv_obj_set_style_bg_color(object, SPICEOS_BLUE_TITLE, 0);
    lv_obj_set_style_bg_opa(object, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(object, SPICEOS_TEXT_WHITE, 0);
    lv_obj_set_style_radius(object, 0, 0);
}

void spiceos_styles_init(void) {
    /* Huvudbakgrund (Amiga Workbench grå) */
    lv_style_init(&style_win_bg);
    lv_style_set_bg_color(&style_win_bg, SPICEOS_GRAY_BG);
    lv_style_set_bg_opa(&style_win_bg, LV_OPA_COVER);
    lv_style_set_border_width(&style_win_bg, 2);
    lv_style_set_border_color(&style_win_bg, SPICEOS_GRAY_LIGHT);
    lv_style_set_radius(&style_win_bg, 0);
    lv_style_set_pad_all(&style_win_bg, 4);
    lv_style_set_text_color(&style_win_bg, SPICEOS_TEXT_BLACK);

    /* Titellist */
    lv_style_init(&style_titlebar);
    lv_style_set_bg_color(&style_titlebar, SPICEOS_BLUE_TITLE);
    lv_style_set_bg_opa(&style_titlebar, LV_OPA_COVER);
    lv_style_set_text_color(&style_titlebar, SPICEOS_TEXT_WHITE);
    lv_style_set_pad_ver(&style_titlebar, 3);
    lv_style_set_pad_hor(&style_titlebar, 6);
    lv_style_set_radius(&style_titlebar, 0);

    /* Upphöjd ram (Groupbox) */
    lv_style_init(&style_bevel_out);
    lv_style_set_bg_color(&style_bevel_out, SPICEOS_GRAY_BG);
    lv_style_set_bg_opa(&style_bevel_out, LV_OPA_COVER);
    lv_style_set_border_width(&style_bevel_out, 2);
    lv_style_set_border_color(&style_bevel_out, SPICEOS_GRAY_LIGHT);
    lv_style_set_outline_width(&style_bevel_out, 1);
    lv_style_set_outline_color(&style_bevel_out, SPICEOS_GRAY_DARK);
    lv_style_set_radius(&style_bevel_out, 0);
    lv_style_set_pad_all(&style_bevel_out, 6);

    /* Nedsänkt ram (Listor, Viewport, Textfält) */
    lv_style_init(&style_bevel_in);
    lv_style_set_bg_color(&style_bevel_in, lv_color_hex(0x959595));
    lv_style_set_bg_opa(&style_bevel_in, LV_OPA_COVER);
    lv_style_set_border_width(&style_bevel_in, 2);
    lv_style_set_border_color(&style_bevel_in, SPICEOS_GRAY_DARK);
    lv_style_set_radius(&style_bevel_in, 0);
    lv_style_set_pad_all(&style_bevel_in, 4);

    /* Standard MUI-knapp */
    lv_style_init(&style_btn);
    lv_style_set_bg_color(&style_btn, SPICEOS_GRAY_BG);
    lv_style_set_bg_opa(&style_btn, LV_OPA_COVER);
    lv_style_set_border_width(&style_btn, 2);
    lv_style_set_border_color(&style_btn, SPICEOS_GRAY_LIGHT);
    lv_style_set_shadow_width(&style_btn, 0);
    lv_style_set_radius(&style_btn, 0);
    lv_style_set_text_color(&style_btn, SPICEOS_TEXT_BLACK);
    lv_style_set_pad_ver(&style_btn, 4);
    lv_style_set_pad_hor(&style_btn, 10);

    lv_style_init(&style_btn_pressed);
    lv_style_set_bg_color(&style_btn_pressed, SPICEOS_BLUE_TITLE);
    lv_style_set_text_color(&style_btn_pressed, SPICEOS_TEXT_WHITE);
}

/* Hjälpfunktion för knapp med text */
static lv_obj_t * add_spiceos_btn(lv_obj_t * parent, const char * text) {
    lv_obj_t * btn = lv_btn_create(parent);
    lv_obj_add_style(btn, &style_btn, 0);
    lv_obj_add_style(btn, &style_btn_pressed, LV_STATE_PRESSED);
    lv_obj_t * lbl = lv_label_create(btn);
    lv_label_set_text(lbl, text);
    lv_obj_center(lbl);
    return btn;
}

/* Skapar huvudfönster med Amiga-titellist och [Save] [Use] [Cancel] */
lv_obj_t * create_spiceos_window(lv_obj_t * parent, const char * title, lv_coord_t w, lv_coord_t h, bool has_bottom_bar) {
    lv_obj_t * win = lv_obj_create(parent);
    lv_obj_set_size(win, w, h);
    lv_obj_add_style(win, &style_win_bg, 0);
    lv_obj_set_flex_flow(win, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(win, 4, 0);

    /* Titellist */
    lv_obj_t * tbar = lv_obj_create(win);
    lv_obj_set_size(tbar, LV_PCT(100), 26);
    lv_obj_add_style(tbar, &style_titlebar, 0);
    lv_obj_set_flex_flow(tbar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(tbar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

    lv_obj_t * lbl_title = lv_label_create(tbar);
    lv_label_set_text_fmt(lbl_title, "[x] %s", title);

    lv_obj_t * lbl_gadgets = lv_label_create(tbar);
    lv_label_set_text(lbl_gadgets, "[ _ ] [ # ] [ ^ ] [ v ]");

    /* Innehållsyta */
    lv_obj_t * content = lv_obj_create(win);
    lv_obj_set_width(content, LV_PCT(100));
    lv_obj_set_flex_grow(content, 1);
    lv_obj_set_style_bg_opa(content, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(content, 0, 0);
    lv_obj_set_style_pad_all(content, 2, 0);

    /* Bottenrad: Save / Use / Cancel */
    if (has_bottom_bar) {
        lv_obj_t * bbar = lv_obj_create(win);
        lv_obj_set_size(bbar, LV_PCT(100), 34);
        lv_obj_set_style_bg_opa(bbar, LV_OPA_TRANSP, 0);
        lv_obj_set_style_border_width(bbar, 0, 0);
        lv_obj_set_style_pad_all(bbar, 0, 0);
        lv_obj_set_flex_flow(bbar, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(bbar, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

        add_spiceos_btn(bbar, "Save");
        add_spiceos_btn(bbar, "Use");
        add_spiceos_btn(bbar, "Cancel");
    }

    return content;
}

