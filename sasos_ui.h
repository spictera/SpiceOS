#ifndef SASOS_UI_H
#define SASOS_UI_H

#include "lvgl.h"

/* Initierar AmigaOS / SASOS MUI-stilar */
void sasos_styles_init(void);

/* Apply the prototype palette to existing Workbench widgets. */
void sasos_style_bevel(lv_obj_t *object, bool recessed);
void sasos_style_title(lv_obj_t *object);

/* Hjälpfunktion för att skapa ett autentiskt SASOS-fönster med titellist och knappar */
lv_obj_t * create_sasos_window(lv_obj_t * parent, const char * title, lv_coord_t w, lv_coord_t h, bool has_bottom_bar);

/* Vy-byggare */
void build_sys_prefs_ui(lv_obj_t * parent);
void build_settings_mime_ui(lv_obj_t * parent);
void build_network_prefs_ui(lv_obj_t * parent);
void build_bluetooth_manager_ui(lv_obj_t * parent);
void build_omni_player_ui(lv_obj_t * parent);

#endif // SASOS_UI_H

