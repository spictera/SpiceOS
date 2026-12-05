#ifndef SPICEOS_KEYMAP_H
#define SPICEOS_KEYMAP_H
#include <stdint.h>

typedef enum KeymapLayout {
	KEYMAP_US = 0,
	KEYMAP_SE, /* Sweden / Finland */
	KEYMAP_NO, /* Norway */
	KEYMAP_DK, /* Denmark */
	KEYMAP_UK, /* United Kingdom */
	KEYMAP_DE, /* Germany / Austria */
	KEYMAP_FR, /* France (AZERTY) */
	KEYMAP_ES, /* Spain */
	KEYMAP_IT, /* Italy */
	KEYMAP_PT, /* Portugal */
	KEYMAP_PL, /* Poland (Programmers) */
	KEYMAP_COUNT
} KeymapLayout;

enum {
	KEYMAP_TAB = 0x110001,
	KEYMAP_ENTER,
	KEYMAP_BACKSPACE,
	KEYMAP_ESCAPE,
	KEYMAP_UP,
	KEYMAP_DOWN,
	KEYMAP_LEFT,
	KEYMAP_RIGHT,
	KEYMAP_HOME,
	KEYMAP_END,
	KEYMAP_DELETE
};

typedef struct KeymapState {
	KeymapLayout layout;
	unsigned shift,control,alt,caps,num;
	uint32_t dead;
} KeymapState;

void KeymapInit(KeymapState *s, KeymapLayout layout);
unsigned KeymapTranslate(KeymapState *s, uint16_t code, int value, uint32_t out[2]);
const char *KeymapLayoutCode(KeymapLayout);
const char *KeymapLayoutName(KeymapLayout);
KeymapLayout KeymapLayoutFromCode(const char *);
#endif
