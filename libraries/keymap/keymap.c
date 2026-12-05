/* Physical input translation, independent of drivers, LVGL and the current app. */
#include "keymap.h"
#include <stddef.h>

#define DEAD 0x80000000u

typedef struct {
	uint16_t code;
	uint32_t norm, shift, altgr;
} KeyOverride;

typedef struct {
	const KeyOverride *overrides;
	size_t count;
	uint32_t numpad_dec;
} LayoutDef;

void KeymapInit(KeymapState *s, KeymapLayout layout)
{
	*s = (KeymapState){ .layout = (unsigned)layout < KEYMAP_COUNT ? layout : KEYMAP_US, .num = 1 };
}

static uint32_t ToggleCase(uint32_t c)
{
	if (c >= 'a' && c <= 'z') return c - 32;
	if (c >= 'A' && c <= 'Z') return c + 32;
	/* Latin-1 Supplement (À-Ö, Ø-Þ vs à-ö, ø-þ) */
	if ((c >= 0xE0 && c <= 0xF6) || (c >= 0xF8 && c <= 0xFE)) return c - 32;
	if ((c >= 0xC0 && c <= 0xD6) || (c >= 0xD8 && c <= 0xDE)) return c + 32;
	/* Common Central/Eastern European pairs (Ą, Ć, Ę, Ł, Ń, Ś, Ź, Ż, Č, Ď, Ě, Ň, Ř, Š, Ť, Ů, Ž) */
	static const uint16_t ext[][2] = {
		{0x0104,0x0105},{0x0106,0x0107},{0x010C,0x010D},{0x010E,0x010F},{0x0118,0x0119},
		{0x011A,0x011B},{0x0141,0x0142},{0x0143,0x0144},{0x0147,0x0148},{0x0158,0x0159},
		{0x015A,0x015B},{0x0160,0x0161},{0x0164,0x0165},{0x016E,0x016F},{0x0179,0x017A},
		{0x017B,0x017C},{0x017D,0x017E}
	};
	for (size_t i = 0; i < sizeof(ext)/sizeof(ext[0]); i++) {
		if (c == ext[i][0]) return ext[i][1];
		if (c == ext[i][1]) return ext[i][0];
	}
	return c;
}

static uint32_t Compose(uint32_t accent, uint32_t c)
{
	static const struct { uint32_t accent; const char *plain; const uint32_t result[14]; } table[] = {
		{0x00B4, "aeiouyAEIOUYcn", {0xE1,0xE9,0xED,0xF3,0xFA,0xFD,0xC1,0xC9,0xCD,0xD3,0xDA,0xDD,0x107,0x144}},
		{'`',	"aeiouAEIOU",	 {0xE0,0xE8,0xEC,0xF2,0xF9,0xC0,0xC8,0xCC,0xD2,0xD9}},
		{0x00A8, "aeiouyAEIOUY",   {0xE4,0xEB,0xEF,0xF6,0xFC,0xFF,0xC4,0xCB,0xCF,0xD6,0xDC,0x178}},
		{'^',	"aeiouAEIOU",	 {0xE2,0xEA,0xEE,0xF4,0xFB,0xC2,0xCA,0xCE,0xD4,0xDB}},
		{'~',	"anoANO",		 {0xE3,0xF1,0xF5,0xC3,0xD1,0xD5}},
		{0x02C7, "cdenrstzCDENRSTZ",{0x10D,0x10F,0x11B,0x148,0x159,0x161,0x165,0x17E,0x10C,0x10E,0x11A,0x147,0x158,0x160}},
		{0x02DA, "uU",			 {0x16F,0x16E}}
	};
	for (unsigned i = 0; i < sizeof(table)/sizeof(table[0]); i++)
		if (table[i].accent == accent)
			for (unsigned j = 0; table[i].plain[j]; j++)
				if ((uint32_t)table[i].plain[j] == c) return table[i].result[j];
	return 0;
}

/* Overrides relative to base US QWERTY */
static const KeyOverride ov_se[] = {
	{41,0xA7,0xBD,0},{3,'2','"', '@'},{4,'3','#',0xA3},{5,'4',0xA4,'$'},{6,'5','%',0x20AC},
	{7,'6','&',0},{8,'7','/','{'},{9,'8','(','['},{10,'9',')',']'},{11,'0','=','}'},
	{12,'+','?','\\'},{13,DEAD|0xB4,DEAD|'`',0xB1},{18,'e','E',0x20AC},{26,0xE5,0xC5,0},
	{27,DEAD|0xA8,DEAD|'^',DEAD|'~'},{39,0xF6,0xD6,0xF8},{40,0xE4,0xC4,0xE6},
	{43,'\'','*',0xB4},{51,',',';',0},{52,'.',':',0},{53,'-','_',0},{86,'<','>','|'}
};
static const KeyOverride ov_no[] = {
	{41,'|',0xA7,0},{3,'2','"', '@'},{4,'3','#',0xA3},{5,'4',0xA4,'$'},{6,'5','%',0x20AC},
	{7,'6','&',0},{8,'7','/','{'},{9,'8','(','['},{10,'9',')',']'},{11,'0','=','}'},
	{12,'+','?',0},{13,'\\',DEAD|'`',DEAD|0xB4},{18,'e','E',0x20AC},{26,0xE5,0xC5,0},
	{27,DEAD|0xA8,DEAD|'^',DEAD|'~'},{39,0xF8,0xD8,0},{40,0xE6,0xC6,0},
	{43,'\'','*',0},{51,',',';',0},{52,'.',':',0},{53,'-','_',0},{86,'<','>',0}
};
static const KeyOverride ov_dk[] = {
	{41,0xBD,0xA7,0},{3,'2','"', '@'},{4,'3','#',0xA3},{5,'4',0xA4,'$'},{6,'5','%',0x20AC},
	{7,'6','&',0},{8,'7','/','{'},{9,'8','(','['},{10,'9',')',']'},{11,'0','=','}'},
	{12,'+','?',0},{13,DEAD|0xB4,DEAD|'`','|'},{18,'e','E',0x20AC},{26,0xE5,0xC5,0},
	{27,DEAD|0xA8,DEAD|'^',DEAD|'~'},{39,0xE6,0xC6,0},{40,0xF8,0xD8,0},
	{43,'\'','*',0},{51,',',';',0},{52,'.',':',0},{53,'-','_',0},{86,'<','>','\\'}
};
static const KeyOverride ov_uk[] = {
	{41,'`',0xAC,'|'},{3,'2','"',0},{4,'3',0xA3,0},{5,'4','$',0x20AC},
	{40,'\'','@',0},{43,'#','~',0},{86,'\\','|',0}
};
static const KeyOverride ov_de[] = {
	{41,DEAD|'^',0xB0,0},{3,'2','"',0xB2},{4,'3',0xA7,0xB3},{7,'6','&',0},{8,'7','/','{'},
	{9,'8','(','['},{10,'9',')',']'},{11,'0','=','}'},{12,0xDF,'?','\\'},{13,DEAD|0xB4,DEAD|'`',0},
	{16,'q','Q','@'},{18,'e','E',0x20AC},{21,'z','Z',0},{26,0xFC,0xDC,0},{27,'+','*','~'},
	{39,0xF6,0xD6,0},{40,0xE4,0xC4,0},{43,'#','\'',0},{44,'y','Y',0},{50,'m','M',0xB5},
	{51,',',';',0},{52,'.',':',0},{53,'-','_',0},{86,'<','>','|'}
};
static const KeyOverride ov_fr[] = {
	{41,0xB2,0,0},{2,'&','1',0},{3,0xE9,'2','~'},{4,'"','3','#'},{5,'\'','4','{'},
	{6,'(','5','['},{7,'-','6','|'},{8,0xE8,'7','`'},{9,'_','8','\\'},{10,0xE7,'9','^'},
	{11,0xE0,'0','@'},{12,')',0xB0,']'},{13,'=','+','}'},{16,'a','A',0},{17,'z','Z',0},
	{18,'e','E',0x20AC},{26,DEAD|'^',DEAD|0xA8,0},{27,'$',0xA3,0xA4},{30,'q','Q',0},
	{39,'m','M',0},{40,0xF9,'%',0},{43,'*',0xB5,0},{44,'w','W',0},{50,',','?',0},
	{51,';','.',0},{52,':','/',0},{53,'!',0xA7,0},{86,'<','>',0}
};
static const KeyOverride ov_es[] = {
	{41,0xBA,0xAA,'\\'},{2,'1','!','|'},{3,'2','"','@'},{4,'3',0xB7,'#'},{5,'4','$','~'},
	{7,'6','&',0xAC},{8,'7','/',0},{9,'8','(',0},{10,'9',')',0},{11,'0','=',0},
	{12,'\'','?',0},{13,0xA1,0xBF,0},{18,'e','E',0x20AC},{26,DEAD|'`',DEAD|'^','['},
	{27,'+','*',']'},{39,0xF1,0xD1,0},{40,DEAD|0xB4,DEAD|0xA8,'{'},{43,0xE7,0xC7,'}'},
	{51,',',';',0},{52,'.',':',0},{53,'-','_',0},{86,'<','>',0}
};
static const KeyOverride ov_it[] = {
	{41,'\\','|',0},{3,'2','"',0},{4,'3',0xA3,0},{7,'6','&',0},{8,'7','/',0},
	{9,'8','(',0},{10,'9',')',0},{11,'0','=',0},{12,'\'','?',0},{13,0xEC,'^',0},
	{18,'e','E',0x20AC},{26,0xE8,0xE9,'['},{27,'+','*',']'},{39,0xF2,0xE7,'@'},
	{40,0xE0,0xB0,'#'},{43,0xF9,0xA7,0},{51,',',';',0},{52,'.',':',0},{53,'-','_',0},{86,'<','>',0}
};
static const KeyOverride ov_pt[] = {
	{41,'\\','|',0},{3,'2','"','@'},{4,'3','#',0xA3},{5,'4','$',0xA7},{7,'6','&',0},
	{8,'7','/','{'},{9,'8','(','['},{10,'9',')',']'},{11,'0','=','}'},{12,'\'','?',0},
	{13,0xAB,0xBB,0},{18,'e','E',0x20AC},{26,'+','*',DEAD|0xA8},{27,DEAD|0xB4,DEAD|'`',0},
	{39,0xE7,0xC7,0},{40,0xBA,0xAA,0},{43,DEAD|'~',DEAD|'^',0},{51,',',';',0},
	{52,'.',':',0},{53,'-','_',0},{86,'<','>',0}
};
static const KeyOverride ov_pl[] = {
	{18,'e','E',0x0119},{24,'o','O',0xF3},{30,'a','A',0x0105},{31,'s','S',0x015B},
	{38,'l','L',0x0142},{44,'z','Z',0x017C},{45,'x','X',0x017A},{46,'c','C',0x0107},
	{49,'n','N',0x0144},{86,'<','>',0}
};

#define LDEF(arr, dec) { arr, sizeof(arr)/sizeof((arr)[0]), dec }
static const LayoutDef layouts[KEYMAP_COUNT] = {
	[KEYMAP_US] = { NULL, 0, '.' },
	[KEYMAP_SE] = LDEF(ov_se, ','),
	[KEYMAP_NO] = LDEF(ov_no, ','),
	[KEYMAP_DK] = LDEF(ov_dk, ','),
	[KEYMAP_UK] = LDEF(ov_uk, '.'),
	[KEYMAP_DE] = LDEF(ov_de, ','),
	[KEYMAP_FR] = LDEF(ov_fr, ','),
	[KEYMAP_ES] = LDEF(ov_es, ','),
	[KEYMAP_IT] = LDEF(ov_it, ','),
	[KEYMAP_PT] = LDEF(ov_pt, ','),
	[KEYMAP_PL] = LDEF(ov_pl, ',')
};

static uint32_t Special(uint16_t code)
{
	switch(code){case 15:return KEYMAP_TAB;case 28:case 96:return KEYMAP_ENTER;case 14:return KEYMAP_BACKSPACE;case 1:return KEYMAP_ESCAPE;case 103:return KEYMAP_UP;case 108:return KEYMAP_DOWN;case 105:return KEYMAP_LEFT;case 106:return KEYMAP_RIGHT;case 102:return KEYMAP_HOME;case 107:return KEYMAP_END;case 111:return KEYMAP_DELETE;default:return 0;}
}

unsigned KeymapTranslate(KeymapState *s, uint16_t code, int value, uint32_t out[2])
{
	unsigned *modifier = NULL, bit = 0;
	if (code == 42 || code == 54)  { modifier = &s->shift;   bit = code == 42 ? 1 : 2; }
	if (code == 29 || code == 97)  { modifier = &s->control; bit = code == 29 ? 1 : 2; }
	if (code == 56 || code == 100) { modifier = &s->alt;     bit = code == 56 ? 1 : 2; }
	if (modifier) { if (value) *modifier |= bit; else *modifier &= ~bit; return 0; }
	if (code == 58) { if (value == 1) s->caps ^= 1; return 0; }
	if (code == 69) { if (value == 1) s->num ^= 1; return 0; }
	if (!value) return 0;

	uint32_t c = Special(code);
	if (c) { if (s->dead && c == KEYMAP_BACKSPACE) { s->dead = 0; return 0; } s->dead = 0; out[0] = c; return 1; }

	int shift = s->shift != 0;
	int altgr = (s->layout != KEYMAP_US) && ((s->alt & 2) || (s->control && (s->alt & 1)));
	if ((s->control && !altgr) || ((s->alt & 1) && !altgr)) return 0;

	static const char normal[]  = "\0\0" "1234567890-=\0\0qwertyuiop[]\0\0asdfghjkl;'`\0\\zxcvbnm,./";
	static const char shifted[] = "\0\0" "!@#$%^&*()_+\0\0QWERTYUIOP{}\0\0ASDFGHJKL:\"~\0|ZXCVBNM<>?";
	c = code < sizeof(normal) ? (unsigned char)(shift ? shifted[code] : normal[code]) : 0;
	if (code == 57) c = ' ';
	if (code == 86) c = shift ? '>' : '<';

	const LayoutDef *ld = &layouts[s->layout];
	for (size_t i = 0; i < ld->count; i++) 
	{
		if (ld->overrides[i].code == code) 
		{
			if (altgr) c = ld->overrides[i].altgr;
			else c = shift ? ld->overrides[i].shift : ld->overrides[i].norm;
			break;
		}
	}

	int dead = (c & DEAD) != 0;
	c &= ~DEAD;

	if (!altgr && s->caps && !dead) c = ToggleCase(c);
	if (altgr && s->layout == KEYMAP_PL && (shift != (s->caps != 0)) && !dead) c = ToggleCase(c);

	if (code == 55) c = '*';
	if (code == 74) c = '-';
	if (code == 78) c = '+';
	if (code == 98) c = '/';

	if (s->num) {
		switch (code) {
			case 71: c='7'; break; case 72: c='8'; break; case 73: c='9'; break;
			case 75: c='4'; break; case 76: c='5'; break; case 77: c='6'; break;
			case 79: c='1'; break; case 80: c='2'; break; case 81: c='3'; break;
			case 82: c='0'; break; case 83: c=ld->numpad_dec; break;
		}
	} else {
		switch (code) {
			case 71: c=KEYMAP_HOME; break; case 72: c=KEYMAP_UP; break;
			case 75: c=KEYMAP_LEFT; break; case 77: c=KEYMAP_RIGHT; break;
			case 79: c=KEYMAP_END; break; case 80: c=KEYMAP_DOWN; break;
			case 83: c=KEYMAP_DELETE; break;
		}
	}
	if (!c) return 0;
	if (dead) {
		if (!s->dead) { s->dead = c; return 0; }
		out[0] = s->dead;
		s->dead = (s->dead == c) ? 0 : c;
		return 1;
	}
	if (s->dead) {
		uint32_t accent = s->dead;
		s->dead = 0;
		if (c == ' ') { out[0] = accent; return 1; }
		uint32_t combined = Compose(accent, c);
		if (combined) { out[0] = combined; return 1; }
		out[0] = accent;
		out[1] = c;
		return 2;
	}
	out[0] = c;
	return 1;
}

static const char *layout_codes[KEYMAP_COUNT]={"us","se","no","dk","uk","de","fr","es","it","pt","pl"};
static const char *layout_names[KEYMAP_COUNT]={"English (US)","Swedish / Finnish (SE)","Norwegian (NO)","Danish (DK)","English (UK)","German (DE)","French (FR)","Spanish (ES)","Italian (IT)","Portuguese (PT)","Polish (PL)"};
const char *KeymapLayoutCode(KeymapLayout layout){return layout_codes[(unsigned)layout<KEYMAP_COUNT?layout:KEYMAP_US];}
const char *KeymapLayoutName(KeymapLayout layout){return layout_names[(unsigned)layout<KEYMAP_COUNT?layout:KEYMAP_US];}
KeymapLayout KeymapLayoutFromCode(const char *code)
{
	if(code&&code[0]&&code[1])for(unsigned i=0;i<KEYMAP_COUNT;i++)if(code[0]==layout_codes[i][0]&&code[1]==layout_codes[i][1]&&!code[2])return (KeymapLayout)i;
	return KEYMAP_US;
}
