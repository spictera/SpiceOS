#ifndef SPICE_UI_H
#define SPICE_UI_H

#include "lvgl.h"

/* Initierar AmigaOS / SPICEOS MUI-stilar */
void spiceos_styles_init(void);

/* Apply the prototype palette to existing Workbench widgets. */
void spiceos_style_bevel(lv_obj_t *object, bool recessed);
void spiceos_style_title(lv_obj_t *object);

/* Hjälpfunktion för att skapa ett autentiskt SPICEOS-fönster med titellist och knappar */
lv_obj_t * create_spiceos_window(lv_obj_t * parent, const char * title, lv_coord_t w, lv_coord_t h, bool has_bottom_bar);

/* Vy-byggare */
void build_sys_prefs_ui(lv_obj_t * parent);
void build_settings_mime_ui(lv_obj_t * parent);
void build_network_prefs_ui(lv_obj_t * parent);
void build_bluetooth_manager_ui(lv_obj_t * parent);
void build_omni_player_ui(lv_obj_t * parent);

#endif // SPICE_UI_H

