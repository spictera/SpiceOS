/* Signal Vault, an original first-person maze for the Workbench Wasm API. */
#include "workbench_wasm.h"

enum { WIDTH = 192, HEIGHT = 112, SCALE = 1024, SIZE = 9 };
static uint32_t pixels[HEIGHT][WIDTH];
static int16_t chime[2048];
static int player_x = 1536, player_y = 1536, facing;
static uint32_t signals, previous, sound_at, turn_wait;
static int audio;

static const char walls[SIZE][SIZE + 1] = {
	"#########", 
	"#   #   #", 
	"# # # # #", 
	"# #     #", 
	"# ##### #",
	"#   #   #", 
	"### # # #", 
	"#     # #", 
	"#########"
};
static const int beacon_x[] = {7, 1, 7};
static const int beacon_y[] = {1, 7, 7};
static const int wave[32] = {
	0,200,392,569,724,851,946,1004,1024,1004,946,851,724,569,392,200,
	0,-200,-392,-569,-724,-851,-946,-1004,-1024,-1004,-946,-851,-724,-569,-392,-200,
};

static int clear_at(int x,int y)
{
	return x >= 0 && x < SIZE * SCALE && y >= 0 && y < SIZE * SCALE && walls[y / SCALE][x / SCALE] != '#';
}

static void Tone(void)
{
	if (!audio) return;
	for (unsigned i = 0; i < sizeof(chime)/sizeof(chime[0]); ++i)
		chime[i] = wave[(i * 3 / 7) & 31] * (2048 - (int)i) / 512;
	sound_at = 0;
}

static void Render(void)
{
	for (int y = 0; y < HEIGHT; ++y)
	{
		uint32_t color = y < HEIGHT / 2 ? 0xff132435 : 0xff222331;
		for (int x = 0; x < WIDTH; ++x) pixels[y][x] = color;
	}
	int dx = wave[(facing + 8) & 31], dy = wave[facing];
	for (int ray = 0; ray < WIDTH; ray += 3)
	{
		int skew = (ray - WIDTH / 2) * 7;
		int rx = dx - dy * skew / SCALE;
		int ry = dy + dx * skew / SCALE;
		int x = player_x, y = player_y, step;
		int hit = -1;
		for (step = 1; step <= 128; ++step)
		{
			x += rx / 16;
			y += ry / 16;
			if (!clear_at(x,y)) break;
			for (int n = 0; n < 3; ++n)
				if (!(signals & (1u << n)) && x / SCALE == beacon_x[n] &&
					y / SCALE == beacon_y[n]) hit = n;
		}
		int half = 440 / step;

		if (half > HEIGHT / 2) half = HEIGHT / 2;

		uint32_t wall = ((x ^ y) & 128) ? 0xff326d80 : 0xff3d8193;

		if (step > 28) wall = 0xff285267;

		for (int row = HEIGHT / 2 - half; row < HEIGHT / 2 + half; ++row)
			pixels[row][ray] = pixels[row][ray + 1] = pixels[row][ray + 2] = wall;

		if (hit >= 0)
			for (int row = HEIGHT / 2 - 4; row <= HEIGHT / 2 + 4; ++row)
				pixels[row][ray + 1] = 0xffffc45c;
	}
	for (int n = 0; n < 3; ++n)
		for (int y = 5; y < 11; ++y)
			for (int x = 5 + n * 10; x < 11 + n * 10; ++x)
				pixels[y][x] = signals & (1u << n) ? 0xffffc45c : 0xff416176;
	pixels[HEIGHT / 2][WIDTH / 2] = 0xffdaeaff;

	if (signals == 7)
		for (int y = HEIGHT / 2 - 10; y < HEIGHT / 2 + 10; ++y)
			for (int x = WIDTH / 2 - 34; x < WIDTH / 2 + 34; ++x)
				pixels[y][x] = 0xff2a9c7d;
	wb_blit(&pixels[0][0],sizeof(pixels));
}

static void Tick(void)
{
	uint32_t keys = wb_get_keys();
	int32_t x, y;
	uint32_t buttons = 0;
	wb_get_mouse(&x,&y,&buttons);
	int old_x = player_x, old_y = player_y, old_facing = facing;
	uint32_t old_signals = signals;

	if (signals == 7 && (keys & WB_KEY_ENTER))
	{
		player_x = player_y = 1536;
		signals = 0;
		facing = 0;
	}
	uint32_t pressed = keys & ~previous;

	if (pressed & WB_KEY_SPACE) Tone();

	int turn = (!!(keys & WB_KEY_RIGHT) || (buttons && x > WIDTH * 2 / 3)) - (!!(keys & WB_KEY_LEFT) || (buttons && x < WIDTH / 3));

	if (!turn || (pressed & (WB_KEY_LEFT | WB_KEY_RIGHT))) turn_wait = 0;
	if (turn && !turn_wait)
	{
		facing = (facing + turn + 32) & 31;
		turn_wait = 5;
	}
	if (turn_wait) --turn_wait;
	int direction = !!(keys & WB_KEY_UP) - !!(keys & WB_KEY_DOWN);
	int target_x = player_x + direction * wave[(facing + 8) & 31] / 18;
	int target_y = player_y + direction * wave[facing] / 18;

	if (clear_at(target_x,player_y)) player_x = target_x;
	if (clear_at(player_x,target_y)) player_y = target_y;

	for (unsigned n = 0; n < 3; ++n)
	{
		unsigned bit = 1u << n;
		if (!(signals & bit) && player_x / SCALE == beacon_x[n] && player_y / SCALE == beacon_y[n])
		{
			signals |= bit;
			Tone();
		}
	}

	if (audio && sound_at < sizeof(chime))
	{
		int32_t queued = wb_audio_write((const int16_t *)((const char *)chime + sound_at),
										sizeof(chime) - sound_at);
		if (queued >= 0) sound_at += (uint32_t)queued;
		else audio = 0;
	}

	previous = keys;

	if (player_x != old_x || player_y != old_y || facing != old_facing || signals != old_signals)
		Render();
}

void _start(void)
{
	if (wb_create_canvas_window("Signal Vault",WIDTH,HEIGHT, (uint32_t)(uintptr_t)Tick) < 0) return;

	audio = wb_audio_init(44100,1) == 0;
	sound_at = sizeof(chime);
	Render();
}
